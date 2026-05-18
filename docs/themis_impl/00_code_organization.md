# 代码组织总览

本章先回答一个最基本的问题：Themis 在这个仓库里到底分成哪些类，每个类负责什么，调用链怎么串起来。

## 1. QueueDisc 层和缓冲层是分开的

`SBM_BBQ2` 本身并不直接实现 SRAM/HBM 操作。它只是 ns-3 `QueueDisc` 的适配层，把真实包对象、flow id、PIFO rank 和缓冲器连接起来。

关键定义在 `SBM_BBQ2.h`：

```cpp
class SBM_BBQ2 : public QueueDisc
{
public:
  virtual bool DoEnqueue (Ptr<QueueDiscItem> item) override;
  virtual Ptr<QueueDiscItem> DoDequeue (void) override;
  Ptr<QueueDiscItem> lastHBMpkt;
  bool isDequeueing = false;

  struct Pkt {
    Ptr<QueueDiscItem> pktItem;
    int flowid;
  };

  struct PIFO
  {
    struct PifoItem {
      double rank;
      std::shared_ptr<Pkt> pkt;
      int flowid;
      int pktid;
      int pifoid;
    };
    std::priority_queue<PifoItem,std::vector<PifoItem>,CompareItem> pifo_queue;
  };

  class PifoTreeScheduler
  {
  public:
    SBM_BBQ2* m_parent = nullptr;
    void doenqueue(const Pkt &pkt,DataRate linkRate);
    Pkt dodequeue(DataRate linkRate);
    double rank_cal(const Pkt &pkt, int flowid, int pifoid,DataRate linkRate);

    SBM_buffer_BBQ2* m_buffer;
    std::unordered_map<int, PIFO> pifo_map;
    std::unordered_map<int, std::vector<int>> treepath;
  };
};
```

从这段定义可以直接看出三层：

- `SBM_BBQ2`
  负责接 ns-3 `QueueDisc` 接口
- `PifoTreeScheduler`
  负责 PIFO 调度和 rank 计算
- `SBM_buffer_BBQ2`
  负责真实 SRAM/HBM 驻留、迁移、延迟

## 2. 实例化时就把调度器和缓冲器绑在一起

构造函数非常直接：

```cpp
SBM_BBQ2::SBM_BBQ2()
  : m_scheduler(1)
{
  NS_LOG_FUNCTION(this);
  m_scheduler.m_buffer = new SBM_buffer_BBQ2();
  m_scheduler.m_parent = this;
}
```

这意味着：

- 每个 `SBM_BBQ2` 对象内部都自带一个 `SBM_buffer_BBQ2`
- `PifoTreeScheduler` 既能访问缓冲器，也能回调父 `QueueDisc`

所以运行时的真正主链路是：

`QueueDisc -> PifoTreeScheduler -> SBM_buffer_BBQ2`

如果你接下来想顺着 `SBM_BBQ2.cc` 本身逐个函数读代码，而不是按机制读，可以直接跳到 `12_sbm_bbq2_function_walkthrough.md`。

## 3. 缓冲器层的核心状态都在 `SBM_buffer_BBQ2.h`

头文件里最关键的状态定义如下：

```cpp
using Data = std::tuple<FidPid, uint32_t, double>;

std::multiset<Data, PktComp> PacketQueue;
std::multiset<Data, HbmComp> HbmIndex;
std::unordered_map<FidPid, std::multiset<Data, HbmComp>::iterator> hbmIter;
std::unordered_map<RowKey, std::unordered_set<FidPid>, RowKeyHash> row2packets;
std::unordered_map<FidPid, PacketState> m_packetState;
std::unordered_map<FidPid, std::vector<BlockLocation>> pkt2blocks;

double m_admissionRankThreshold = std::numeric_limits<double>::infinity();
double m_sramMaxRank = -1.0;
uint32_t m_sramHigherThanHbmCount = 0;
```

这几个状态各自扮演的角色是：

- `PacketQueue`
  全局 rank 索引。SRAM 驱逐、swap-out 选择都从这里找高 rank 包
- `HbmIndex`
  HBM 中所有包的有序索引。最小元素就是 off-chip min rank
- `hbmIter`
  `fidpid -> HbmIndex iterator` 的反查，加速删除
- `row2packets`
  HBM row 到包集合的反向索引，供 row 级 swap-in 使用
- `m_packetState`
  记录包此刻在 SRAM 还是 HBM，是否正在迁移
- `pkt2blocks`
  包对应哪些 HBM block

## 4. 实验入口和算法实现是分开的

在 `scratch/myTopo_SBM.cc` 中，实验只是把某个 `QueueDisc` 挂到交换机链路上：

```cpp
TrafficControlHelper tchAccess, tchBackbone;
tchBackbone.SetRootQueueDisc("ns3::SBM_BBQ",
                             "LinkRate",StringValue(BACKBONE_RATE),
                             "PktSize", UintegerValue(PKTSIZE));
```

这里说明两件事：

- `scratch/` 文件只负责拓扑、流量和安装 queue disc
- 算法逻辑全部在 `src/traffic-control/model/`

同时也说明：当前默认脚本挂的是 `SBM_BBQ`，不是 `SBM_BBQ2`。

### 4.1 不是“每个端口都自动挂一个 SBM”

`myTopo_SBM.cc` 里链路先被创建成 `NetDeviceContainer devices[i]`：

```cpp
for (int i = 0; i < SERVER_CNT; ++i)
{
  int j = i / (SERVER_CNT / LEAF_CNT);
  devices[device_cnt] = accessHelper.Install(leafNodes.Get(j), serverNodes.Get(i));
  device_cnt++;
}

for (int i = 0; i < LEAF_CNT; ++i)
  for (int j = 0; j < SPINE_CNT; ++j)
  {
    devices[device_cnt] = backboneHelper.Install(leafNodes.Get(i), spineNodes.Get(j));
    device_cnt++;
  }
```

后面真正安装 `SBM` 的只有：

```cpp
tchBackbone.SetRootQueueDisc("ns3::SBM_BBQ",
                             "LinkRate",StringValue(BACKBONE_RATE),
                             "PktSize", UintegerValue(PKTSIZE));

for (int i = SERVER_CNT; i <LINK_CNT  ; ++i)
{
  tchBackbone.Install(devices[i].Get(0));
}
```

这说明当前默认实验并不是“所有链路两端端口都挂一个 `SBM` queue disc”，而是：

- access 链路没有挂 `SBM`
- backbone 链路才挂 `SBM`
- 每条 backbone 链路也只对 `devices[i].Get(0)` 这一端安装

在这份脚本里，`backboneHelper.Install(leaf, spine)` 的第 `0` 个设备是 `leaf` 侧设备，因此这里实际上是把 `SBM` 装在叶交换机朝 spine 的发送端口上。

### 4.2 每调用一次 `Install(device)`，都会新建一个 `QueueDisc` 实例

`TrafficControlHelper::Install (Ptr<NetDevice> d)` 的关键代码是：

```cpp
m_queueDiscs.clear ();
m_queueDiscs.resize (m_queueDiscFactory.size ());

for (auto i = m_queueDiscFactory.size (); i-- > 0; )
  {
    m_queueDiscs[i] = m_queueDiscFactory[i].CreateQueueDisc (m_queueDiscs);
  }

if (!m_queueDiscs.empty () && m_queueDiscs[0])
  {
    tc->SetRootQueueDiscOnDevice (d, m_queueDiscs[0]);
    container.Add (m_queueDiscs[0]);
  }
```

所以 `tchBackbone.Install(devices[i].Get(0))` 每调用一次，都会：

- 重新 `CreateQueueDisc`
- 生成一个新的 root `QueueDisc` 对象
- 再把这个新对象绑到当前 `NetDevice`

因此不会出现“多个端口共用同一个 `SBM_BBQ2` 对象”的情况。

### 4.3 每个 `SBM_BBQ2` 都会创建自己独立的 `SBM_buffer_BBQ2`

`SBM_BBQ2` 构造函数本身也写死了每实例独占一个 buffer：

```cpp
SBM_BBQ2::SBM_BBQ2()
  : m_scheduler(1)
{
  m_scheduler.m_buffer = new SBM_buffer_BBQ2();
  m_scheduler.m_parent = this;
}
```

因此对象关系是：

- 一个安装到端口上的 `SBM_BBQ2`
- 对应一个独立的 `PifoTreeScheduler`
- 对应一个独立的 `SBM_buffer_BBQ2`

不会存在“多个 `SBM_BBQ2` 指向同一个 `SBM_buffer_BBQ2`”的共享设计，除非代码后续显式改写构造逻辑；当前仓库没有这样做。

### 4.3.1 这在仿真语义上等价于“每端口独占一块 SRAM/HBM”

以 `BBQ2` 为例，buffer 头文件直接把 SRAM 容量写成：

```cpp
static const uint32_t TOTAL_SRAM_BYTES = 5 * 1024 * 1024;
```

HBM 几何则在 `InitializeHBM()` 里初始化为：

```cpp
m_hbm = std::vector<std::vector<std::vector<std::vector<std::vector<bool>>>>>(16,
        std::vector<std::vector<std::vector<std::vector<bool>>>>(4,
          std::vector<std::vector<std::vector<bool>>>(4,
            std::vector<std::vector<bool>>(1024*32,
              std::vector<bool>(32, false)
            )
          )
        )
      );
```

这对应的逻辑容量是：

- `16` 个 PC
- 每个 PC `4` 个 BG
- 每个 BG `4` 个 bank
- 每个 bank `32768` 个 row
- 每个 row `32` 个 `col`
- 每个 `col` 表示 `32B` block

所以单个 buffer 的 HBM 逻辑容量是：

- `16 * 4 * 4 * 32768 * 32 * 32B`
- 也就是 `8,589,934,592B`
- 约等于 `8 GiB`

因此如果某个端口安装的是 `SBM_BBQ2`，那么在仿真语义上它确实等价于：

- 一个私有 `5 MiB` SRAM
- 加一个私有 `8 GiB` HBM

这里的“独占”是指对象模型和容量语义独占，而不是说程序真的给每个端口分配了一块实体 8GB DRAM 芯片。代码里 `m_hbm` 只是该端口 buffer 自己维护的一份占用位图/地址空间状态。

更重要的是，当前实现**没有**任何全局共享内存池：

- 没有跨端口共享 `SBM_buffer`
- 没有跨端口共享 `m_hbm`
- 没有一个交换机级别的统一 SRAM/HBM 容量约束

所以只要两个端口各自装了 `SBM` queue disc，它们就会各自拥有一套独立的缓冲状态，彼此之间不会因为“共用同一块 HBM”而发生容量竞争。

### 4.3.2 当前脚本里各变体也基本沿用同样的容量建模

当前默认脚本并不总是安装 `BBQ2`：

- `myTopo_SBM.cc` 安装的是 `SBM_BBQ`
- `myTopo_SBM_Single.cc` 安装的是 `SBM_basic`

但这两个变体的 buffer 也都是“每实例独立建模”：

- `SBM_buffer_BBQ` 同样写死了 `TOTAL_SRAM_BYTES = 5 * 1024 * 1024`
- `SBM_buffer_basic` 在构造函数里把 `m_sramCapacityBytes` 初始化为 `5 * 1024 * 1024`
- 它们也都各自调用 `InitializeHBM()` 建自己的 `m_hbm`

所以就这个仓库当前实现来说，更准确的理解应当是：

- `QueueDisc` 粒度的私有缓冲器模型
- 而不是交换机粒度的统一共享缓存模型

### 4.3.3 这会对实验结论造成什么影响

会有影响，而且影响是结构性的。

如果真实目标对象是：

- 一台带共享 SRAM / HBM 池的交换机
- 多个端口共同竞争同一块 on-chip / off-chip 容量

那么当前这个项目并没有把这种“交换机级共享缓存”真正建出来。它建出来的是：

- 每个已安装 `SBM` 的输出端口
- 各自维护一套独立 buffer
- 各自独立做 admission / swap-out / swap-in / off-chip min rank

因此下面这些现象在当前模型里**看不到**，或会被明显弱化：

- 端口之间争抢同一块共享 SRAM 的容量竞争
- 一个端口拥塞导致别的端口可用缓存减少
- 全交换机级别的动态 headroom 复用
- 跨端口共享门限或共享 off-chip min rank
- 多个热点输出端口之间因为共用 HBM 而相互拖累

更具体地说，当前代码里的 `m_admissionRankThreshold`、`HbmIndex`、`PacketQueue` 都是：

- **每端口本地状态**

而不是：

- **交换机全局状态**

所以如果论文层面要论证的是“共享缓存交换机上的全局缓存管理收益”，那么当前实现通常会：

- 高估单个端口可独占的缓存资源
- 低估多热点端口同时活跃时的相互干扰
- 低估真实共享缓存中的端口间耦合

### 4.3.4 但哪些结论仍然是有参考价值的

尽管它不是严格的共享缓存交换机模型，下面这些结论通常仍然有参考意义：

- **单瓶颈输出端口** 上 rank-based admission 是否比无门限/局部门限更好
- 在一个固定端口上，`swap-out / swap-in / batch write / row pull` 是否能降低 HBM 访问代价
- HBM row locality 和批访问对时延/命中率的影响方向
- 当某个端口是主要拥塞口时，Themis 类机制对该端口队列行为的改善

也就是说，这个项目更像是在研究：

- **per-egress-port 的分层缓存管理器**

而不是完整地研究：

- **switch-wide shared-buffer allocator**

### 4.3.5 在当前两个 `myTopo` 场景里，这种近似各自意味着什么

- `myTopo_SBM_Single.cc`
  默认是一个非常强的单热点/单瓶颈场景，唯一装 `SBM` 的 backbone 端口正好位于汇聚口。因此在这个脚本里，per-port buffer 模型和“看一个瓶颈输出端口会怎样”是比较一致的。
- `myTopo_SBM.cc`
  是多 leaf、多 spine 的更大拓扑，但 `SBM` 只装在 leaf uplink 上，而且每个 uplink 各自拥有独立缓存。这个场景下可以研究每个 uplink 本地策略的效果，但不能把结果直接解释成“整台共享缓存交换机”的全局行为。

### 4.4 `myTopo_SBM.cc` 如何创建 leaf-spine 拓扑

`myTopo_SBM.cc` 顶部先把规模参数写死：

```cpp
static const int LEAF_CNT = 9;
static const int SPINE_CNT = 4;
static const int SERVER_CNT = 144;
static const int LINK_CNT = LEAF_CNT * SPINE_CNT + SERVER_CNT;
```

然后在 `main()` 中按这三个节点集合真正建点：

```cpp
serverNodes.Create(SERVER_CNT);
leafNodes.Create(LEAF_CNT);
spineNodes.Create(SPINE_CNT);
nodes = NodeContainer(leafNodes, spineNodes, serverNodes);
```

接下来链路不是一次性由某个“fat-tree helper”自动生成，而是手写两层循环：

```cpp
for (int i = 0; i < SERVER_CNT; ++i)
{
  int j = i / (SERVER_CNT / LEAF_CNT);
  devices[device_cnt] = accessHelper.Install(leafNodes.Get(j), serverNodes.Get(i));
  device_cnt++;
}

for (int i = 0; i < LEAF_CNT; ++i)
  for (int j = 0; j < SPINE_CNT; ++j)
  {
    devices[device_cnt] = backboneHelper.Install(leafNodes.Get(i), spineNodes.Get(j));
    device_cnt++;
  }
```

这两段代码的含义是：

- 先创建 `144` 条 access 链路
- 第 `i` 台 server 通过 `j = i / (144 / 9)` 映射到某个 leaf
- 因此每个 leaf 下面挂 `16` 台 server
- 再创建 `9 * 4 = 36` 条 backbone 链路
- 每个 leaf 与每个 spine 全互连

所以 `myTopo_SBM.cc` 的物理结构就是：

- `9` 个 leaf
- `4` 个 spine
- 每个 leaf 下 `16` 台 server
- 每个 leaf 上联所有 `4` 个 spine

这不是通用 fat-tree 生成器，而是一个固定参数的两层 leaf-spine。

#### 4.4.1 leaf-spine 下哪些端口安装了 `SBM`

安装代码是：

```cpp
tchBackbone.SetRootQueueDisc("ns3::SBM_BBQ",
                             "LinkRate",StringValue(BACKBONE_RATE),
                             "PktSize", UintegerValue(PKTSIZE));

for (int i = SERVER_CNT; i <LINK_CNT  ; ++i)
{
  tchBackbone.Install(devices[i].Get(0));
}
```

而 `devices[i]` 的生成顺序是：

- `0 ... SERVER_CNT-1`
  access 链路，`leaf <-> server`
- `SERVER_CNT ... LINK_CNT-1`
  backbone 链路，`leaf <-> spine`

因此在 `myTopo_SBM.cc` 中真正安装 `SBM` 的端口只有：

- 所有 backbone 链路上的 `devices[i].Get(0)` 端口

结合创建链路时的调用：

```cpp
devices[device_cnt] = backboneHelper.Install(leafNodes.Get(i), spineNodes.Get(j));
```

可以看出这里的 `Get(0)` 对应 `leafNodes.Get(i)` 这一侧设备。也就是说：

- 每个 leaf 朝每个 spine 的发送端口都装了一个 `SBM`
- spine 朝 leaf 的那一侧没有装
- leaf 到 server 的 access 端口也没有装

所以 leaf-spine 拓扑下安装 `SBM` 的准确范围是：

- `9 * 4 = 36` 个 leaf uplink 端口
- 其余 server-facing 和 spine-facing 端口都不装

#### 4.4.2 leaf-spine 默认 trace 是否形成 incast

从拓扑上说，leaf-spine 当然允许汇聚流量出现，但当前默认 `myTopo_SBM.cc` 读的流量文件：

```cpp
TraceFlow web_search("traffic_gen/SBMws/ws_load_0.5.txt", TraceFlow::WebSearch);
```

其源宿选择来自 `traffic_gen/traffic_gen_SBM.py`：

```python
src = random.randint(0,143)
dst = random.randint(0,143)
while dst == src:
    dst = random.randint(0,143)
```

也就是说默认 WebSearch trace 是：

- `0..143` 之间的随机源
- `0..143` 之间的随机目的
- 整体是 many-to-many

对默认文件 `traffic_gen/SBMws/ws_load_0.5.txt` 做目的地址统计后，可以看到：

- `unique_dst = 144`
- 最大的单个目的地址只收到 `52 / 5071` 条流

因此这份默认 trace 不是“显式构造的 incast trace”，而是：

- 会自然出现一些随机汇聚
- 但整体更接近多对多背景流

另外还要注意当前 `SBM` 的安装位置只在 `leaf -> spine` uplink。即使默认 trace 中某个目的 server 短时收到多路汇聚，真正的接收侧热点更可能出现在：

- 目标 leaf 的下行 access 端口
- 或目标 leaf 的入向 backbone 侧

而这些端口在当前脚本里都没有安装 `SBM`。

### 4.5 `myTopo_SBM_Single.cc` 的“单节点”其实是退化版 leaf-spine

`myTopo_SBM_Single.cc` 并不是“只有一个交换机节点”，它只是把同样的模板缩到最小：

```cpp
static const int LEAF_CNT = 1;
static const int SPINE_CNT = 1;
static const int SERVER_CNT = 32;
static const int LINK_CNT = LEAF_CNT * SPINE_CNT + SERVER_CNT;
```

建点代码和 `myTopo_SBM.cc` 完全同构：

```cpp
serverNodes.Create(SERVER_CNT);
leafNodes.Create(LEAF_CNT);
spineNodes.Create(SPINE_CNT);
nodes = NodeContainer(leafNodes, spineNodes, serverNodes);
```

连边代码也还是同一个模板：

```cpp
for (int i = 0; i < SERVER_CNT; ++i)
{
  int j = i / (SERVER_CNT / LEAF_CNT);
  devices[device_cnt] = accessHelper.Install(leafNodes.Get(j), serverNodes.Get(i));
  device_cnt++;
}

for (int i = 0; i < LEAF_CNT; ++i)
  for (int j = 0; j < SPINE_CNT; ++j)
  {
    devices[device_cnt] = backboneHelper.Install(leafNodes.Get(i), spineNodes.Get(j));
    device_cnt++;
  }
```

由于这里：

- `LEAF_CNT = 1`
- `SPINE_CNT = 1`
- `SERVER_CNT = 32`

所以结果退化成：

- `32` 台 server 全挂在同一个 leaf 下
- 这个 leaf 再通过一条 backbone 链路连到唯一一个 spine

因此 README 里的“单节点拓扑”更准确地说是：

- `1 leaf + 1 spine + 32 server`
- 也就是最小规模的 leaf-spine，而不是纯粹单交换机

#### 4.5.1 single 拓扑下哪些端口安装了 `SBM`

安装代码是：

```cpp
tchBackbone.SetRootQueueDisc("ns3::SBM_basic","LinkRate",StringValue(BACKBONE_RATE),"PktSize", UintegerValue(PKTSIZE));
for (int i = SERVER_CNT; i <LINK_CNT  ; ++i)
{
  tchBackbone.Install(devices[i].Get(0));
}
```

在 single 拓扑里：

- `SERVER_CNT = 32`
- `LINK_CNT = 33`

所以这个循环只会命中一个条目：

- `devices[32].Get(0)`

而 `devices[32]` 正是唯一一条 backbone 链路：

- `leafNodes.Get(0) <-> spineNodes.Get(0)`

因此 single 拓扑里安装 `SBM` 的端口只有一个：

- 唯一 leaf 朝唯一 spine 的发送端口

没有安装 `SBM` 的端口包括：

- `32` 个 server 到 leaf 的 access 端口
- spine 朝 leaf 的那个 backbone 反向端口

#### 4.5.2 single 默认 trace 是显式 incast

`myTopo_SBM_Single.cc` 读的是：

```cpp
TraceFlow web_search("traffic_gen/SBMsingle_50/single_load_0.8.txt", TraceFlow::WebSearch);
```

而它的 `ScheduleFlowInput()` 不是把目的端解释成 server id，而是：

```cpp
Address sinkAddress(InetSocketAddress(
    interfaces[flow_input.dst-1].GetAddress(1), flow_input.dport));
...
ApplicationContainer sinkApp =
    sinkHelper.Install(spineNodes.Get(flow_input.dst-33));
```

这说明在 single 拓扑里，`dst = 33` 实际上映射到：

- 唯一的 `spineNodes.Get(0)`

对默认文件 `traffic_gen/SBMsingle_50/single_load_0.8.txt` 做目的地址统计后，结果是：

- `33 1847`

也就是这 `1847` 条流全部发往同一个目的 `33`。因此 single 默认场景不是“可能出现 incast”，而是：

- 明确的 many-to-one
- 所有 server 向唯一 spine 汇聚
- 这是一个显式构造的 incast / hotspot 场景

再结合前面的端口安装位置可知，当前脚本把 `SBM` 装在唯一的 `leaf -> spine` backbone 发送端口上，因此它正好位于这个 incast 的瓶颈口。

### 4.6 两个 `myTopo` 脚本的地址和链路属性也是同一个模板

两份脚本都把每条点到点链路存在 `devices[i]` 中，再逐链路分配一个 `/24` 子网：

```cpp
Ipv4AddressHelper address;
for (int i = 0; i < LINK_CNT; i++)
{
  std::ostringstream subset;
  subset << "10.1." << i + 1 << ".0";
  address.SetBase(subset.str().c_str(), "255.255.255.0");
  interfaces[i] = address.Assign(devices[i]);
}
```

这意味着：

- 每条 access / backbone 链路都有独立三层子网
- 路由由 `Ipv4GlobalRoutingHelper::PopulateRoutingTables()` 自动生成

链路属性则由两个 `PointToPointHelper` 固定：

- access 链路用 `ACCESS_RATE`
- backbone 链路用 `BACKBONE_RATE`
- 两者都用同一个 `DELAY`
- 底层 netdevice queue 都先设成很大的 `DropTailQueue`

所以 `myTopo` 里的“拓扑创建”实际上可以拆成四步：

1. 创建 `leaf / spine / server` 三类节点
2. 用 access loop 和 backbone loop 连线
3. 给每条链路分一个独立子网
4. 再在选中的 backbone 发送端口上安装 `SBM` queue disc

## 5. 数据进入算法前，还会在应用层被打 tag

`rank_cal` 里的 `SFF/Worse` 会读取 `TenantTag`。这个 tag 来源于发包代码：

```cpp
Ptr<Packet> packet = Create<Packet>(pktSize);
MyFlowIdTag flowidtag;
flowidtag.SetMyFlowId(m_flowId);
packet->AddPacketTag(flowidtag);

TenantTag tag;
tag.SetTenantId(flow_info[m_flowId].size);
packet->AddPacketTag(tag);
m_socket->Send(packet);
```

所以 `rank` 不是缓冲层自己推出来的，而是：

1. 应用层先把 tenant / priority 信息写到 `TenantTag`
2. `QueueDisc` 从五元组中提 flow id
3. `PifoTreeScheduler::rank_cal` 再结合 `TenantTag` 和 `exp*.txt` 算出 `finalRank`

## 6. 这一层最重要的认识

Themis 在这个仓库里不是一个单一函数，而是三部分协作出来的：

- `SBM_BBQ2` 决定“什么时候接收/什么时候出队”
- `PifoTreeScheduler` 决定“谁逻辑上最应该先发”
- `SBM_buffer_BBQ2` 决定“这个包现在物理上在 SRAM 还是 HBM，是否需要迁移，何时可真正交付”

只有把这三层放在一起，才能看清后面的 admission、swap-out、swap-in 为什么能工作。
