# SBM_BBQ2 函数级走读

本章不再按机制拆分，而是直接顺着 `src/traffic-control/model/SBM_BBQ2.{h,cc}` 解释每个函数到底做了什么、改了哪些状态、调用了哪些下游逻辑。`SBM_buffer_BBQ2` 的细节仍然放在前面的机制章节里，但这里会把关键调用点重新串起来。

## 1. 头文件先定义了这几个运行时角色

`SBM_BBQ2.h` 先把运行时对象关系固定下来：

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

  class PifoTreeScheduler
  {
  public:
    SBM_BBQ2* m_parent = nullptr;
    SBM_buffer_BBQ2* m_buffer;
    void doenqueue(const Pkt &pkt,DataRate linkRate);
    Pkt dodequeue(DataRate linkRate);
    double rank_cal(const Pkt &pkt, int flowid, int pifoid,DataRate linkRate);
  };
};
```

这里已经能看出 `BBQ2` 的分层：

- `SBM_BBQ2` 只负责对接 ns-3 `QueueDisc`
- `PifoTreeScheduler` 负责 rank 和 root PIFO
- `SBM_buffer_BBQ2` 负责 SRAM / HBM 驻留和迁移

所以后面几乎所有函数都可以归到两条主线：

1. `QueueDisc` 外壳函数
2. `PifoTreeScheduler` 核心函数

## 2. `SBM_BBQ2` 外壳函数

### 2.1 构造函数 `SBM_BBQ2::SBM_BBQ2`

```cpp
SBM_BBQ2::SBM_BBQ2()
  : m_scheduler(1)
{
  NS_LOG_FUNCTION(this);
  m_scheduler.m_buffer = new SBM_buffer_BBQ2();
  m_scheduler.m_parent = this;
}
```

作用很直接：

- 创建根 PIFO id 为 `1` 的调度器
- 给调度器挂上 `SBM_buffer_BBQ2`
- 让调度器能回调父对象 `SBM_BBQ2`

这一步决定了后续调用链始终是：

`DoEnqueue/DoDequeue -> PifoTreeScheduler -> SBM_buffer_BBQ2`

和其他变体的区别只有 buffer 类型不同：

- `SBM_BBQ` 挂 `SBM_buffer_BBQ`
- `SBM_DT` 挂 `SBM_buffer_DT`
- `SBM_basic` 挂 `SBM_buffer_basic`

### 2.2 `GetTypeId`

```cpp
TypeId SBM_BBQ2::GetTypeId(void)
{
  static TypeId tid = TypeId("ns3::SBM_BBQ2")
    .SetParent<QueueDisc>()
    .SetGroupName("TrafficControl")
    .AddConstructor<SBM_BBQ2>()
    .AddAttribute ("LinkRate",
                   "The rate of the output link (e.g., 10Mbps, 1Gbps)",
                   StringValue ("10Mbps"),
                   MakeStringAccessor (&SBM_BBQ2::m_linkRateString),
                   MakeStringChecker ())
    .AddAttribute ("PktSize",
                   "PktSize",
                   UintegerValue(1500),
                   MakeUintegerAccessor (&SBM_BBQ2::m_pktSize),
                   MakeUintegerChecker<uint32_t> ());
  return tid;
}
```

它只是把 `BBQ2` 注册成 ns-3 的 `QueueDisc` 类型，并暴露两个属性：

- `LinkRate`
- `PktSize`

这里没有算法逻辑，但后面的 `InitializeParams` 会依赖这两个属性计算串行化间隔 `delay`。

### 2.3 `CheckConfig`

```cpp
bool SBM_BBQ2::CheckConfig(void)
{
  NS_LOG_FUNCTION(this);
  return true;
}
```

当前实现没有做任何配置检查，始终返回 `true`。这意味着：

- 没检查是否有内部队列
- 没检查调度文件是否存在
- 没检查 `LinkRate`/`PktSize` 是否合理

这和其他几个变体一致，都是一个空实现。

### 2.4 `InitializeParams`

```cpp
void SBM_BBQ2::InitializeParams(void)
{
  m_linkRate = DataRate (m_linkRateString);
  ReadScheduleAlgo(SCHEDULING_ALGORITHM, m_scheduler);
  delay = Seconds ((double)m_pktSize / (m_linkRate.GetBitRate()/8));
  m_lastExitTime = Seconds(0);
  Time firstdelay = Seconds(2.0000);
  Simulator::Schedule (firstdelay, &SBM_BBQ2::TryDequeue, this);
}
```

这个函数完成三件事：

1. 把字符串形式的 `LinkRate` 转成 `DataRate`
2. 读取 `expWorse.txt` 一类调度配置，初始化 `pifo_map/treepath/m_flowParam`
3. 计算一个包的理想串行化时间 `delay`，并在 `2s` 时启动周期性 `TryDequeue`

这里的 `delay` 不是 HBM 延迟，而是“链路上一个包的发送时间”。`TryDequeue` 会用它来控制 `Run()` 的触发节奏。

和其他变体的区别：

- `SBM_BBQ2`、`SBM_DT`、`SBM_basic` 都维护 `m_lastExitTime`
- `SBM_BBQ` 没有这套链路空闲判断，它的 `TryDequeue` 每个 `delay` 都直接 `Run()`

### 2.5 `TryDequeue`

```cpp
void SBM_BBQ2::TryDequeue ()
{
  Time now = Simulator::Now();
  if (now >= m_lastExitTime) {
    Run();
  }
  Simulator::Schedule (delay/10, &SBM_BBQ2::TryDequeue, this);
}
```

这个函数是 `BBQ2` 的“主动轮询出队器”。

它的语义是：

- 只有当前时间已经超过上一个包的发送完成时间 `m_lastExitTime`，才调用 `Run()`
- 不等一个完整 `delay` 再检查，而是每 `delay/10` 轮询一次

这样做的效果是：

- 不会像 `SBM_BBQ` 那样固定步长出队
- HBM 包读回完成后，只要 `lastHBMpkt` 就绪，就能更快被真正发出

对照 `SBM_BBQ`：

```cpp
void SBM_BBQ::TryDequeue ()
{
  Run();
  Simulator::Schedule (delay, &SBM_BBQ::TryDequeue, this);
}
```

`BBQ` 没有 `m_lastExitTime` 约束，也没有细粒度轮询。

### 2.6 `TryBufferMove`

```cpp
void SBM_BBQ2::TryBufferMove ()
{
  auto buf = m_scheduler.m_buffer;

  if (buf->m_sramMaxRank > buf->m_admissionRankThreshold &&
      buf->m_sramHigherThanHbmCount >= 30 &&
      buf->isMovingBatchNum < 3)
    {
      buf->isMovingBatchNum++;
      buf->MoveBatchToHbm();
    }
  Simulator::Schedule (delay, &SBM_BBQ2::TryBufferMove, this);
}
```

这是 `BBQ2` 里唯一显式写出来的“后台纠偏线程”。

它本来想表达的语义是：

- 如果 SRAM 当前最大 rank 已经大于 HBM 最小 rank
- 且这种逆序状态累计到 `30` 个包
- 并且当前 in-flight swap-out batch 少于 `3`
- 就主动触发一次 `MoveBatchToHbm`

但是当前默认路径里它**没有生效**，因为 `InitializeParams` 并没有调度它。也就是说，这个函数现在更像一个未接线的实验性机制。

这是 `BBQ2` 和其他变体的一个重要区别：

- `BBQ` / `DT` / `basic` 连这个后台钩子都没有
- `BBQ2` 有这段代码，但默认也没启用

### 2.7 `UnlockDequeue`

```cpp
void SBM_BBQ2::UnlockDequeue(FidPid fidpid)
{
  auto* buf = m_scheduler.m_buffer;
  auto it = buf->m_packetState.find(fidpid);
  if (it != buf->m_packetState.end()) {
    buf->m_packetState.erase(it);
  }
  isDequeueing = false;
}
```

这个函数只在“队首包在 HBM”时被异步回调。

它做两件事：

- 从 `m_packetState` 删除这个包的最终状态
- 清掉 `isDequeueing`，允许下一次真正出队

`BBQ2` 和 `BBQ`/`DT`/`basic` 的区别在这里很明显：

- `BBQ2` 的 `UnlockDequeue` 带 `fidpid` 参数，说明它在解锁时还要收尾删除具体包状态
- `BBQ` / `DT` / `basic` 的 `UnlockDequeue()` 只是 `isDequeueing = false`

这反映了 `BBQ2` 的 HBM 出队状态管理更细：真正删 `m_packetState` 被推迟到 HBM 读完成时。

### 2.8 `DoEnqueue`

```cpp
bool SBM_BBQ2::DoEnqueue(Ptr<QueueDiscItem> item)
{
  int flowid = GetFlowId(item);
  if (flowid == 1e9) {
    DropBeforeEnqueue(item, "QueueLimit");
    return false;
  }
  m_scheduler.doenqueue(Pkt(item, flowid), m_linkRate);
  return true;
}
```

`DoEnqueue` 是 ns-3 真正的入队入口。流程非常短：

1. 从五元组里提 flow id
2. 交给 `PifoTreeScheduler::doenqueue`

但这里有一个实现细节要单独指出：`GetFlowId()` 的失败返回值是 `65534`，不是 `1e9`。因此这里的：

```cpp
if (flowid == 1e9) { ... }
```

在当前代码里几乎不可达。也就是说：

- 非 TCP/UDP 或解析失败的包不会在这里被正确拒绝
- 它们会带着 `65534` 继续往下走
- 之后如果 `treepath` 没有 `65534`，`doenqueue` 才会静默返回

对照：

- `SBM_DT::DoEnqueue` 和 `SBM_basic::DoEnqueue` 检查的是 `65534`
- `SBM_BBQ::DoEnqueue` 和 `BBQ2` 一样，用了 `1e9`

### 2.9 `DoDequeue`

```cpp
Ptr<QueueDiscItem> SBM_BBQ2::DoDequeue(void)
{
  if(isDequeueing){
    return nullptr;
  }
  if(lastHBMpkt!=nullptr){
    Ptr<QueueDiscItem> item = lastHBMpkt;
    lastHBMpkt = nullptr;
    m_lastExitTime = Simulator::Now()+delay;
    return item;
  }

  Pkt pkt = m_scheduler.dodequeue(m_linkRate);
  if(pkt.pktItem != nullptr) m_lastExitTime = Simulator::Now()+delay;
  return pkt.pktItem;
}
```

这是 `BBQ2` 出队外壳的核心。

它有三种返回路径：

1. `isDequeueing == true`
   说明上一个 HBM 队首包还在读，当前返回空
2. `lastHBMpkt != nullptr`
   说明上一次 HBM 读已经完成，这次把真实包交出去
3. 其余情况
   调用 `m_scheduler.dodequeue()` 选下一个包

这里的关键点是：

- `DoDequeue` 自己不碰 SRAM/HBM 结构
- 它只负责“是否允许出队”和“何时把异步读回的包真正交给链路”
- 只要这次确实交付了一个包，就把 `m_lastExitTime` 设为 `now + delay`

和其他变体的区别：

- `BBQ2`、`DT`、`basic` 都会更新 `m_lastExitTime`
- `BBQ` 在 `DoDequeue` 里不更新发送完成时间

### 2.10 `DoPeek`

```cpp
Ptr<const QueueDiscItem> SBM_BBQ2::DoPeek(void)
{
  return nullptr;
}
```

当前没有实现 peek 语义。这和其他变体一致。

### 2.11 `GetFlowId`

```cpp
int SBM_BBQ2::GetFlowId(Ptr<QueueDiscItem> item)
{
  Ptr<Ipv4QueueDiscItem> ipItem = DynamicCast<Ipv4QueueDiscItem> (item);
  if (!ipItem)
    return 65534;

  Ipv4Header ipH = ipItem->GetHeader ();
  uint8_t proto = ipH.GetProtocol ();
  uint16_t sport = 0, dport = 0;

  if (proto == 6)
    {
      TcpHeader th;
      if (item->GetPacket()->PeekHeader (th) == 0) return 65534;
      sport = th.GetSourcePort ();
      dport = th.GetDestinationPort ();
    }
  else if (proto == 17)
    {
      UdpHeader uh;
      if (item->GetPacket()->PeekHeader (uh) == 0) return 65534;
      sport = uh.GetSourcePort ();
      dport = uh.GetDestinationPort ();
    }
  else
    {
      return 65534;
    }

  int fid = 65534;
  if (sport < 65500)      fid = sport;
  else if (dport < 65500) fid = dport;
  return fid;
}
```

这个函数并不做真正的五元组 hash，而是用一个很工程化的规则取 flow id：

- 优先用 TCP/UDP 源端口
- 否则用目的端口
- 端口必须小于 `65500`

所以 `expWorse.txt` 里的 flow id 需要和发流脚本中的端口设计对应起来。

这和其他变体基本一致。

### 2.12 `ReadScheduleAlgo`

```cpp
void SBM_BBQ2::ReadScheduleAlgo(const std::string &filename, PifoTreeScheduler &scheduler)
{
  std::ifstream infile(filename);
  if (!infile.is_open()) {
    std::vector<std::tuple<int,std::string,std::vector<std::tuple<int,bool,int>>>> pifo_cfg;
    pifo_cfg.emplace_back(100, "VC", std::vector<std::tuple<int,bool,int>>{});
    std::unordered_map<int, std::vector<int>> flowpath;
    flowpath[1001] = {100};
    scheduler.initialize_params(pifo_cfg, flowpath, 100);
    return;
  }

  ...

  if (in_pifo_section) {
    ...
    scheduler.totalWeight += param;
    scheduler.m_flowParam[cid] = param;
    children.emplace_back(cid, ispifo, param);
  }
  else if (in_flow_section) {
    ...
    flowpath[flowid] = path;
  }

  int root = flowpath.empty() ? 100 : flowpath.begin()->second[0];
  scheduler.initialize_params(pifo_config, flowpath, root);
}
```

这个函数负责把 `expWorse.txt` 一类文件解析成三部分运行时状态：

- `pifo_config`
- `flowpath`
- `m_flowParam / totalWeight`

其中最重要的是两件事：

1. PIFO 子节点条目里的 `param` 被写进 `m_flowParam`
   这会直接影响 `VC/SP/RR` 的 rank 计算
2. root 取的是“某条 flow path 的第一个 PIFO”
   所以当前实现默认就是单 root PIFO 出口

这里还有一个容易忽略的实现风险。代码里累加的是：

```cpp
scheduler.totalWeight += param;
```

但 `SBM_BBQ2.h` 里 `totalWeight` 只声明成：

```cpp
int totalWeight;
```

`PifoTreeScheduler` 构造函数没有显式把它初始化成 `0`。因此 `VC` 分支是否从正确的总权重开始计算，实际上依赖对象初始内存状态；这不是 `BBQ2` 独有的问题，`BBQ / DT / basic` 也沿用了同样的写法。

这段解析逻辑和其他变体基本一致，但 `BBQ2` 的文档里必须单独强调一件事：

- `dodequeue()` 只从 `m_root` 对应的队列出队
- 因此虽然配置文件格式支持一般 path，当前实验使用仍然依赖单 root 结构

## 3. `PifoTreeScheduler` 内部函数

### 3.1 `Pkt::Pkt` 和 `PifoTreeScheduler::PifoTreeScheduler`

```cpp
SBM_BBQ2::Pkt::Pkt()
  : pktItem(nullptr), flowid(0) {}

SBM_BBQ2::Pkt::Pkt(Ptr<QueueDiscItem> pkt, int fid)
  : pktItem(pkt), flowid(fid) {}

SBM_BBQ2::PifoTreeScheduler::PifoTreeScheduler(int rootid)
  : m_buffer(nullptr), m_root(rootid) {}
```

这几个构造函数没有算法逻辑，只是把：

- 包对象
- flow id
- root PIFO id

封装成调度器能直接使用的对象。

### 3.2 `initialize_params`

```cpp
void SBM_BBQ2::PifoTreeScheduler::initialize_params(
  const std::vector<std::tuple<int,std::string,std::vector<std::tuple<int,bool,int>>>> &pifo_config,
  const std::unordered_map<int, std::vector<int>> &treepaths, int root) {

  m_outputFile.open("./SBMResult/Worse/BBQ2_worse_ratio_0.2_output.txt");
  m_root = root;
  for (const auto &cfg : pifo_config) {
    int pid = std::get<0>(cfg);
    std::string algo = std::get<1>(cfg);
    auto cnode = std::get<2>(cfg);
    pifo_map[pid] = PIFO(pid, algo, cnode);
  }

  for (const auto &kv : treepaths) {
    treepath[kv.first] = kv.second;
  }
}
```

它做的是纯粹的数据落盘：

- 打开统计输出文件
- 记录 `m_root`
- 初始化 `pifo_map`
- 初始化 flow 到 path 的映射 `treepath`

注意这里没有递归构树，也没有把 packet 插入非 root 的 PIFO。当前实现更像“用 path 决定 final rank 的计算路径”，不是完整的多层 PIFO 运行时展开。

另外，`children_node` 虽然被存进了 `PIFO(pid, algo, cnode)`，但后续 `doenqueue/dodequeue` 并不会沿着 `children_node` 逐层传播包对象；运行时真正被使用的只有：

- `treepath[fid]`
- `path.back()`
- `m_root`

### 3.3 `rank_cal`

```cpp
double SBM_BBQ2::PifoTreeScheduler::rank_cal(const Pkt &pkt, int flowid, int pifoid,DataRate LinkRate)
{
  if (pifo_map[pifoid].schedule_algorithm == "VC") {
    ...
  }else if (pifo_map[pifoid].schedule_algorithm == "FIFO") {
    return Simulator::Now().GetSeconds();
  }else if (pifo_map[pifoid].schedule_algorithm == "SP") {
    ...
  }else if (pifo_map[pifoid].schedule_algorithm == "RR") {
    ...
  }else if (pifo_map[pifoid].schedule_algorithm == "SFF"){
    TenantTag tag;
    ...
    double rank = static_cast<double>(key)*1e6 + (seq++);
    return rank;
  }else if (pifo_map[pifoid].schedule_algorithm == "Worse"){
    TenantTag tag;
    ...
    double rank = static_cast<double>(key)*1e11 + (last_seq++);
    return rank;
  }
  return Simulator::Now().GetSeconds();
}
```

`rank_cal` 是 `BBQ2` 的统一优先级入口。每个包进入 PIFO 前都要先经过它。

各分支含义是：

- `VC`
  按虚拟完成时间计算 WFQ 风格 rank
- `FIFO`
  用当前时间作为 rank
- `SP`
  用 `priority * 1e6 + local_seq`
- `RR`
  用轮次号和 flow id 打散
- `SFF`
  从 `TenantTag` 读 tenant id，形成 `key * 1e6 + per-key seq`
- `Worse`
  从 `TenantTag` 读 tenant id，形成 `key * 1e11 + global seq`

两个实现细节最重要：

1. `m_flowParam[flowid]` 的来源不是包本身，而是调度文件里每个 child 的 `param`
2. `TenantTag` 是应用层打进去的，不是 `QueueDisc` 自己生成的

和其他变体的区别：

- `BBQ2` 支持 `Worse`
- `BBQ` 没有 `Worse` 分支
- `DT` / `basic` 写的是 `"SSF"`，而 `BBQ2` / `BBQ` 写的是 `"SFF"`

### 3.4 `doenqueue`

```cpp
void SBM_BBQ2::PifoTreeScheduler::doenqueue(const Pkt &pkt,DataRate LinkRate)
{
  int fid = pkt.flowid;
  if (treepath.find(fid) == treepath.end()){
    return;
  }

  const auto &path = treepath[fid];
  std::vector<double> ranks;
  for (int pid : path) {
    ranks.push_back(rank_cal(pkt, fid, pid,LinkRate));
  }

  double finalRank = ranks.back();
  fid2pktid[fid] = fid2pktid[fid]+1;
  int pktid = fid2pktid[fid];
  FidPid fidpid = MakeFidPid(static_cast<Fid>(fid), static_cast<Seq>(pktid));

  m_buffer->AcceptPacket(pkt.pktItem, fidpid,finalRank);
  auto pktPtr = std::make_shared<Pkt>(pkt);
  PIFO::PifoItem finalItem(finalRank, pktPtr, fid, pktid, path.back());
  pifo_map[path.back()].pifo_queue.push(finalItem);
}
```

这个函数把“调度视角”和“物理缓存视角”同时更新：

1. 依据 `treepath` 计算 path 上每一级 PIFO 的 rank
2. 取最后一级的 `ranks.back()` 作为 `finalRank`
3. 为这个 flow 分配单调递增的 `pktid`
4. 把 `(pkt, fidpid, finalRank)` 交给 `AcceptPacket`
5. 无论 admission 后它最终落在 SRAM、HBM 还是后续被丢，都会先把一个 `PifoItem` 推入 root PIFO

第 5 点是 `BBQ2` 和 `DT/basic` 最关键的区别之一。

在 `DT/basic` 里，代码是：

```cpp
m_buffer->AcceptPacket(pkt.pktItem, fidpid);
if(m_buffer->m_packetLocation.find(fidpid) != m_buffer->m_packetLocation.end()){
  PIFO::PifoItem finalItem(finalRank, pkt, fid, pktid, path.back());
  pifo_map[path.back()].pifo_queue.push(finalItem);
}else{
  DropNum++;
}
```

也就是说：

- `DT/basic` 先看 buffer 是否真的收下这个包
- 只有收下后才把它推进 PIFO

而 `BBQ2/BBQ` 不是这样。它们允许 PIFO 里先存在“逻辑项”，之后如果包在 buffer 侧被丢、未 flush 或已迁走，再由 `dodequeue()` 清理 stale item。

### 3.5 `dodequeue`

这是 `BBQ2` 最关键的函数，负责把 root PIFO 的逻辑顺序和 `SBM_buffer_BBQ2` 的物理状态拼起来。

#### 第一步：从 root PIFO 跳过 stale item

```cpp
while (!rootQ.pifo_queue.empty()) {
  const auto& topItem = rootQ.pifo_queue.top();
  ...
  if (m_buffer->IsPacketInBuffer(fidpid)) {
    rootQ.pifo_queue.pop();
    found = true;
    break;
  } else {
    if (m_buffer->m_packetState.find(fidpid) == m_buffer->m_packetState.end())
    {
      DropNum++;
    }
    rootQ.pifo_queue.pop();
    if(rootQ.pifo_queue.empty()){
      return Pkt(nullptr, -1);
    }
  }
}
```

这段循环的意义是：

- root PIFO 顶部不一定真有有效包
- 可能只是一个已经失效的逻辑项
- 所以先用 `IsPacketInBuffer(fidpid)` 做一次物理校验

这一步正是为了兜住前面 `doenqueue` 的“先入 PIFO，后看 buffer”的策略。

#### 第二步：如果包在 HBM，走异步读路径

```cpp
if (m_buffer->IsPacketInHBM(fidpid)) {
  if (m_buffer->m_sramUsedBytes > pullThreshold * SBM_buffer_BBQ2::TOTAL_SRAM_BYTES
      && m_buffer->isMovingBatchNum < 3)
  {
    m_buffer->isMovingBatchNum++;
    m_buffer->MoveBatchToHbm();
  }
  m_parent->isDequeueing = true;
  latency = m_buffer->CalculateDelay(m_buffer->pkt2blocks[fidpid], 0,Simulator::Now().GetSeconds());

  ...

  st->second.ispacketMoving = 1;
  ...
  m_buffer->HbmIndex.erase(hit->second);
  m_buffer->hbmIter.erase(hit);
  m_buffer->UpdateAdmissionThreshold();

  Simulator::Schedule(Seconds(latency), &SBM_buffer_BBQ2::FreeHBMBlocks, m_buffer, fidpid);
  Simulator::Schedule(Seconds(latency), &SBM_BBQ2::UnlockDequeue, m_parent,fidpid);
  m_parent->lastHBMpkt = result->pktItem;
  return Pkt(nullptr, -1);
}
```

这一段对应“如果调度选中的队首包在 HBM，该怎么处理”：

1. 如果 SRAM 还高于 50%，顺手再做一轮 `swap-out`
2. 置 `isDequeueing = true`
3. 用 `pkt2blocks[fidpid]` 计算 HBM 读延迟
4. 把包标成 `ispacketMoving = 1`
5. 从 `HbmIndex/hbmIter` 删掉它，避免它继续参与 off-chip min rank
6. 延迟到期后分别回调：
   - `FreeHBMBlocks(fidpid)`
   - `UnlockDequeue(fidpid)`
7. 当前并不返回真实包，只是把它暂存在 `lastHBMpkt`

所以 `dodequeue` 在 HBM 分支里做的不是“直接出队”，而是“发起一次异步出队事务”。

和其他变体的差异：

- `BBQ2` 会先把包从 `HbmIndex` 里摘掉，并把 `ispacketMoving` 置 1
- `BBQ` 直接 `erase m_packetState` 和 `pkt2blocks`
- `DT/basic` 没有 `HbmIndex/hbmIter/ispacketMoving` 这套状态

另一个细节是 `LatencyTag`：

- `DT/basic` 在 HBM 分支里会把 `latency` 写进包 tag，再把包放到 `lastHBMpkt`
- `BBQ2` 没有在 HBM 分支里给 `result->pktItem` 打 `LatencyTag`

#### 第三步：如果包在 SRAM，直接从 working set 删除

```cpp
} else {
  m_buffer->PopFromWorking(fidpid);
  dequeuefromSRAM++;
}
...
LatencyTag tag;
tag.SetLatency(latency);
GetPointer(result->pktItem->GetPacket())->AddPacketTag(tag);
return *result;
```

SRAM 分支很简单：

- 直接调用 `PopFromWorking(fidpid)` 从 SRAM 工作集删除该包
- 继续把真实包返回给 `DoDequeue`

这里虽然也统一打了 `LatencyTag`，但 `latency` 在 SRAM 路径下仍然是 `0`。

#### 第四步：周期统计

`dodequeue` 里还有一大段每 `100` 个包输出一次统计：

- SRAM 命中率
- HBM 额外延迟
- 当前时间
- `DropNum`

这部分不影响核心调度语义，只是实验日志输出。

和 `BBQ` 的差异是：

- `BBQ2` 每 `100` 个包输出一次
- `BBQ` 每 `1000` 个包输出一次

## 4. `BBQ2` 和其他变体的函数级差异总结

当前这个仓库里能直接对照的其他变体是：

- `SBM_BBQ`
- `SBM_DT`
- `SBM_basic`

这个 checkout 里没有 `SBM_OCCAMY.cc`，所以这里不再继续把 `occamy` 当作可直接对照的源码对象。

### 4.1 对 `SBM_BBQ` 的差异

`BBQ2` 相对 `BBQ` 主要多了这些实现点：

- `TryDequeue` 受 `m_lastExitTime` 约束，`BBQ` 没有
- `TryBufferMove` 这个后台纠偏钩子只在 `BBQ2` 里出现
- `rank_cal` 额外支持 `Worse`
- HBM 出队时，`BBQ2` 会把包从 `HbmIndex` 移除、更新门限、延迟到 `UnlockDequeue(fidpid)` 再删 `m_packetState`
- `BBQ` 的 HBM 出队更粗糙，提前删状态，不维护精细的 moving 状态

### 4.2 对 `SBM_DT` / `SBM_basic` 的差异

`BBQ2` 相对 `DT/basic` 的差异更大，核心在 admission 语义和 stale item 处理：

- `BBQ2::AcceptPacket` 吃的是 `finalRank`，说明 admission 是 rank-driven
- `DT/basic::AcceptPacket` 不吃 `rank`，buffer 侧用的是其他局部规则
- `BBQ2/BBQ` 总是先把逻辑项推入 PIFO，出队时再跳过 stale item
- `DT/basic` 只有包真的落进 buffer 才推进 PIFO
- `BBQ2` HBM 路径有 `HbmIndex/hbmIter/row2packets/ispacketMoving`
- `DT/basic` 没有 off-chip min rank 和 row 级 swap-in 这一套

### 4.3 一句话概括

如果只看 `SBM_BBQ2.cc` 这一层，`BBQ2` 的独特点并不是“多了一个新的调度算法”，而是：

- `QueueDisc` 外壳开始显式配合异步 HBM 出队
- root PIFO 允许存在 stale item，并在出队时清理
- 调度器和 buffer 的交互已经变成“rank 决定 admission，再由 HBM 指数和回调维护物理位置”

这三点合起来，才是 `BBQ2` 和 `BBQ / DT / basic` 的本质区别。
