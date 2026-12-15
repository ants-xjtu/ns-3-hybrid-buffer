# Hybrid Buffer Router README

## 1. 项目概览

这个仓库是在 ns-3 上扩展出来的一套 hybrid-buffer 路由器/交换机流量管理模型。项目的核心目标，是在路由器的 traffic manager 中同时建模：

- `SRAM`：片上高速缓冲，用于低时延存取
- `DRAM/HBM`：片外大容量缓冲，用于承接溢出或被驱逐的数据
- `WCache`：写入 DRAM 之前的中间写缓存
- `VOQ`：按输出端口和优先级组织的虚拟输出队列
- `Credit + Egress Buffer`：由出口缓存剩余空间驱动的拉式出队

如果只看“路由器实现部分”，主线代码基本集中在：

- `src/traffic-control/model/`
- `src/traffic-control/helper/`
- `examples/hybrid-buffer/helper/`

其中：

- `src/traffic-control/model/` 是数据面和控制面的核心实现
- `src/traffic-control/helper/traffic-manager-helper.*` 负责把各个模块装配成一个可运行的 router traffic manager
- `examples/hybrid-buffer/helper/` 负责实验拓扑、挂载 queue disc、安装 traffic manager、接 tracing 和输出结果

## 2. 整体框架

从逻辑上，这个项目里的路由器可以理解为下面这条处理链：

```text
入包
  -> TrafficControlLayer 计算包的目标输出端口 / 优先级 / rank
  -> TrafficManager 做 admission control
  -> 进入对应 VOQ
     - 优先进入 SRAM
     - 或直接进入 DRAM/WCache
     - 或在拥塞时从 SRAM 驱逐到 DRAM
  -> OutputQueueManager 根据 egress buffer 剩余空间发 credit
  -> CreditScheduler 从对应 port 的 VOQ 集合中选包
  -> 包进入端口 queue disc
  -> 从 SRAM 或 DRAM 异步读出
  -> 读完成后真正从端口发出
```

可以把 `TrafficManager` 看成总控，它把以下几个部件串起来：

- buffer model：`OnChipBuffer`、`OffChipBuffer`
- queue model：`VirtualOutputQueueManager`、各个 `VOQ`
- policy model：`AdmissionControl`、`EvictionControl`
- scheduler：`CreditScheduler`
- egress side：`OutputQueueManager`

## 3. 目录导读

### 3.1 路由器核心实现

- `src/traffic-control/model/traffic-manager.*`
  - 路由器流量管理总控
  - 负责 admission、enqueue、dequeue、evict、read-complete、统计与 trace

- `src/traffic-control/model/traffic-manager-config.*`
  - traffic manager 的统一配置入口
  - 描述端口数、优先级数、buffer model、SRAM/DRAM 参数、policy、调度层次等

- `src/traffic-control/model/on-chip-buffer.*`
  - SRAM 模型
  - 负责片上 buffer 的分配、释放和读写 trace

- `src/traffic-control/model/off-chip-buffer.*`
  - DRAM/HBM + WCache 模型
  - 负责 DRAM bundle 分配、请求下发到内存系统、读写完成回调、WCache/DRAM 资源统计

- `src/traffic-control/model/virtual-output-queue.*`
  - VOQ 抽象基类
  - 维护每个队列的字节数、包数、SRAM/DRAM 占用、丢包、到达/出队统计、状态机

- `src/traffic-control/model/hybrid-virtual-output-queue.*`
  - `SRAM_EVICT_DRAM` 模式下使用
  - SRAM 和 DRAM 分别放在两个内部队列中
  - 正常优先从 SRAM 出队，拥塞后允许从 SRAM 批量驱逐到 DRAM

- `src/traffic-control/model/unified-virtual-output-queue.*`
  - `SRAM_ONLY` / `DRAM_DIRECT` 模式下使用
  - SRAM 和 DRAM 包共存于一个主队列中，按包当前位置决定出队方式

- `src/traffic-control/model/output-queue-manager.*`
  - 每个输出端口一个
  - 维护 egress buffer 占用，并把可用空间转成 credit 发回 traffic manager

- `src/traffic-control/model/credit-scheduler.*`
  - credit 驱动的调度器
  - 用于“某个端口要从哪些 VOQ 拉包”，也用于“从哪些 VOQ 做驱逐”

### 3.2 策略实现

- `src/traffic-control/model/admission-control.*`
  - admission control 抽象接口，返回三种结果：
  - `DROP`
  - `ENQUEUE_SRAM`
  - `ENQUEUE_DRAM`

- `src/traffic-control/model/DT-admission-control.*`
  - DT 策略下的准入控制
  - 优先检查 SRAM 是否可接收，否则在 `HYBRID` 模式下尝试落到 DRAM

- `src/traffic-control/model/eviction-control.*`
  - eviction control 抽象接口

- `src/traffic-control/model/DT-eviction-control.*`
  - DT 策略下的驱逐控制
  - 根据每个 VOQ 的 SRAM 占用、总长度和 priority 对应的 alpha，决定队列是否进入 `CONGEST`

此外仓库还实现了：

- `bandwidth-aware-*`
- `occamy-*`

这些对应不同 buffer management 策略，实验中会通过 `bm` 参数切换。

### 3.3 路由器装配层

- `src/traffic-control/helper/traffic-manager-helper.*`
  - 把 `TrafficManager`、`OnChipBuffer`、`OffChipBuffer`、`VOQManager`、`AdmissionControl`、`EvictionControl`、`DramScheduler`、`MemorySystem`、`OutputQueueManager` 组装到一个 router node 上
  - 同时建立 credit scheduler 和 eviction scheduler

### 3.4 实验层

- `examples/hybrid-buffer/helper/sim-helper.*`
  - 仿真实验基类，负责统一的 setup/run/finish 生命周期

- `examples/hybrid-buffer/helper/star-sim-base.*`
  - 单交换机星型拓扑实验框架
  - 负责创建拓扑、安装 queue disc、安装 traffic manager、接 tracing、导出 CSV

- `examples/hybrid-buffer/helper/star-sim-helper.*`
  - 最常用的实验入口
  - 在 `StarSimBase` 之上补充默认流量和默认 packet filter

- `examples/hybrid-buffer/star-sim-tests/*.cc`
  - 具体实验用例
  - 通过命令行参数切换不同 BM 策略和拓扑/流量配置

## 4. 路由器工作方式

## 4.1 包是如何被分类的

在进入 traffic manager 之前，`TrafficControlLayer` 会先给包写入一组和流量管理有关的元数据，包括：

- `tmDstPort`：目标输出端口
- `tmTrafficClass`：优先级/traffic class
- `rank`：用于 DRAM 调度或排序的秩
- `sramBufferOccupy` / `wcacheChunckOccupy`
- `dramBundleId` / `dramBundleOffset`
- `readStart/readEnd/queueEnd/arrive/depart`

因此，traffic manager 后续的所有决策，本质上都建立在“包已经带着目标 port、priority 和 memory metadata”这个前提上。

## 4.2 VOQ 组织方式

项目使用 `VOQ = port x traffic class` 的组织方式：

- 一个输出端口下有多个优先级队列
- `TrafficManager::MapVOQId(port, tc)` 把二元组映射到一维 VOQ id
- `VirtualOutputQueueManager` 统一管理全部 VOQ

默认情况下：

- credit scheduler：按端口建立，每个端口只在自己的 VOQ 集合里选包
- eviction scheduler：按优先级分组，同一优先级下对多个端口轮询驱逐

这意味着：

- 出队路径更偏向“按端口调度”
- 驱逐路径更偏向“按优先级协调”

## 4.3 Admission：新包进来后发生什么

入口在 `TrafficManager::CheckAdmission()`。

以 `DTAdmissionControl` 为例，准入逻辑大致是：

1. 根据包长计算需要多少个 SRAM buffer 和 WCache chunk
2. 检查该 VOQ 是否已超过最大队列长度
3. 如果 SRAM 仍有足够空闲，并且该 VOQ 的 SRAM 占用满足 DT 条件，则进入 SRAM
4. 如果当前是 `HYBRID` admission policy，并且 WCache/DRAM 还有空间，则进入 DRAM
5. 否则直接丢弃

准入结果有三类：

- `ENQUEUE_SRAM`
- `ENQUEUE_DRAM`
- `DROP`

## 4.4 SRAM 路径

当结果为 `ENQUEUE_SRAM` 时：

1. `OnChipBuffer::Write()` 分配 SRAM buffer，并把包的位置标记为 `SRAM`
2. 包进入对应 VOQ
3. `TrafficManager` 更新全局统计
4. 对应端口的 `OutputQueueManager` 发起 `CreditRequest()`
5. 若出口有空间，credit scheduler 会立刻尝试从该端口的 VOQ 中拉包

SRAM 的特点是：

- 读写近似即时
- 主要受 buffer 数量约束
- 被看作低时延主路径

## 4.5 DRAM 路径

当结果为 `ENQUEUE_DRAM` 时：

1. `TrafficManager` 为该 VOQ 查找或新建一个 `DramBundle`
2. 给包设置 `dramBundleId` 和 `dramBundleOffset`
3. `OffChipBuffer::MapChannelId()` 为 bundle 内各 chunk 分配 channel
4. `OffChipBuffer::Write()` 先占用 WCache，再向 `DramRequestScheduler` 发送写请求
5. VOQ 侧同时记录该包已经属于 DRAM

这里的关键点有两个：

- DRAM 不是按“单包独立存放”建模，而是按 `bundle` 批组织
- 写入 DRAM 是异步完成的，中间经过 `WCache -> DramRequestScheduler -> MemorySystem`

## 4.6 Eviction：为什么会从 SRAM 驱逐到 DRAM

在 `SRAM_EVICT_DRAM` 模式下，系统会周期性/事件驱动地检查是否需要驱逐。

以 `DTEvictionControl` 为例：

- 它遍历所有 VOQ
- 若某个 VOQ 的 SRAM 占用相对剩余 SRAM 过高，且总队列长度高于 `evictLowTh`
- 则把该 VOQ 状态从 `STABLE` 置为 `CONGEST`

一旦满足 DRAM 侧资源条件：

- 还有空闲 `DramBundle`
- `WCache` 至少能容纳一个完整 DRAM buffer 对应的 chunk 数

就会触发 `TrafficManager::DoEvict()`：

1. eviction scheduler 选出一个待驱逐 VOQ
2. 从该 VOQ 的 SRAM 队列头部取一批包
3. 为这一批包新建 `DramBundle`
4. `OnChipBuffer::Read(item, false)` 释放 SRAM，但不立即回送端口
5. `OffChipBuffer::Write(item)` 把这批包写入 DRAM

因此，驱逐并不是“出队”，而是“在队列内部把数据位置从 SRAM 迁移到 DRAM”。

## 4.7 Credit 驱动的出队

这个项目的出队不是 push，而是 pull。

流程如下：

1. 每个端口有一个 `OutputQueueManager`
2. 它维护自己的 `egressBufferOccupy`
3. 当 egress buffer 有空余且达到 credit 粒度时，向 `TrafficManager::CreditReceived()` 发 credit
4. `TrafficManager` 调用该端口对应的 credit scheduler
5. scheduler 从该端口的 VOQ 集合中选一批包
6. 包先进入端口 queue disc，再从 SRAM 或 DRAM 发起真正读取

其中：

- 如果包在 SRAM，`OnChipBuffer::Read()` 立即完成
- 如果包在 DRAM，`OffChipBuffer::Read()` 会向 DRAM scheduler 发送读请求，等异步完成后才触发 `ReadComplete()`

## 4.8 端口 queue disc 与真正发包

包从 VOQ 取出后，不是马上发到链路，而是先交给该端口的 root qdisc。

在 `StarSimBase::SetupRouterQueueDisc()` 里，路由器端口默认安装：

- 根节点：`PrioQueueDisc`
- 子节点：8 个 `OutputQueueDisc`

因此整个端口出口路径是：

```text
VOQ -> OutputQueueManager -> PrioQueueDisc/OutputQueueDisc -> NetDevice -> 链路
```

当内存读取完成时，`TrafficManager::ReadComplete()` 会：

- 标记该包已经读完
- 记录读时延
- 重新触发 `OutputQueueManager::Run()`

这样 queue disc 才能继续把“已经取到数据的包”真正发往设备。

## 5. 支持的几种 buffer model

`TrafficManagerConfig::BufferModel` 里主要有三种模式：

- `SRAM_ONLY`
  - 只使用 SRAM
  - 不发生 DRAM 驱逐

- `SRAM_EVICT_DRAM`
  - 包先进入 SRAM
  - 拥塞时再从 SRAM 驱逐到 DRAM
  - 典型 VOQ 实现是 `HybridVirtualOutputQueue`

- `DRAM_DIRECT`
  - 准入时允许直接进入 DRAM
  - 典型搭配是 `HYBRID` admission policy
  - 典型 VOQ 实现是 `UnifiedVirtualOutputQueue`

从实验命名上看，仓库常用的几种组合包括：

- `DT`
- `DT-SPILL`
- `OCCAMY`
- `BBM`

## 6. 关键配置项

最重要的配置都集中在 `TrafficManagerConfig`：

- `nPort`：端口数
- `nTrafficClass`：优先级数
- `bufferModel`：SRAM-only / SRAM-evict-DRAM / DRAM-direct
- `sramBufferSize`、`sramBufferNum`
- `dramBufferSize`、`dramBufferNum`
- `wcacheChunckSize`、`wcacheChunckNum`
- `dramAtomicOpsize`、`dramChannelNum`、`dramClockPeriod`、`dramConfigPath`
- `egressBufferSize`
- `bmPolicy`
- `admissionPolicy`
- `schedulerHierarchy`
- `m_protectedMap`

其中 `m_protectedMap` 用于声明“受保护队列”，这些 VOQ 会被标为 `sramOnly`，不会被驱逐到 DRAM。

## 7. 实验框架怎么用

推荐从 `StarSimHelper` 入手，因为它已经把大部分实验流程封装好了。

一个典型实验会经历：

1. `Initialize()`
   - 配拓扑参数
   - 配传输层
   - 配路由
   - 配流量参数

2. `Setup()`
   - 创建拓扑
   - 安装 host qdisc
   - 安装 router qdisc
   - 配 packet filter
   - 安装 `TrafficManager`
   - 接入 `MemorySystem`
   - 创建流量
   - 打开 tracing

3. `Run()`
   - 启动仿真
   - 导出 flow monitor 和各类 CSV trace

最简单的示例程序是：

- `examples/hybrid-buffer/hybrid-buffer-example.cc`

它内部直接构造一个：

```cpp
hb::StarSimHelper simHelper("example");
simHelper.EnableAllTracing();
simHelper.Run();
```

## 8. 快速上手

## 8.1 编译

Ramulator 以 Git 子模块的形式放在 `third-party/ramulator`。首次克隆时可用
`git clone --recurse-submodules`。已有仓库在拉取更新或切换到本分支后，
从仓库根目录执行以下命令，检出主仓库指定的 Ramulator 版本并构建。

```bash
git submodule update --init --recursive -- third-party/ramulator
./ns3 configure --enable-examples --enable-tests
./ns3 build
```

## 8.2 跑最简单示例

```bash
./ns3 run hybrid-buffer-example
```

这个示例使用 `StarSimHelper`，会自动完成拓扑创建、traffic manager 安装和 tracing。
根目录的 `switch_HBM_config.yaml` 是指向 Ramulator 子模块中同名文件的符号链接。

## 8.3 跑一个更接近论文/实验脚本的用例

```bash
./ns3 run "star-sim-test-01 --bm=DT"
```

这个用例会：

- 建一个 6 端口星型拓扑
- 配 100Gbps 链路
- 选择 `DT` 这组 buffer management 组合
- 产生多条流并打开 tracing

你也可以切换为：

```bash
./ns3 run "star-sim-test-01 --bm=DT-SPILL"
./ns3 run "star-sim-test-01 --bm=OCCAMY"
./ns3 run "star-sim-test-01 --bm=BBM"
```

## 8.4 仿真统计与骨干网汇总

开启 tracing 后，仿真会根据场景配置生成以下统计文件。

- `tm-stats-*.csv`
- `voq-stats-*.csv`
- `packet-read-latency-*.csv`
- `packet-admin-*.csv`
- `sram-buffer-usage-*.csv`
- `dram-buffer-usage-*.csv`
- `wcache-usage-*.csv`
- `sram-throughput-*.csv`
- `dram-throughput-*.csv`
- `wcache-throughput-*.csv`
- `port-throughput-*.csv`
- `egress-buffer-usage-*.csv`

MAWI 和 SNDlib 批量实验共用 `examples/hybrid-buffer/tools/` 下的两个脚本。
`process_backbone_summary_data.py` 汇总场景内 `data/runs/` 中的全部算法和负载，
包括之前批次的结果。分负载数据写入 `data/summary/by-load/`，跨负载汇总表为
`data/summary/across-load/bm-summary.csv`。
运行脚本根据 `--enable-baseline-plot` 等选项选择绘图组，再调用
`plot_backbone_summary_outputs.py` 从分负载数据生成 `plots/` 下的对比图。
使用 `--plot-only` 时会沿用已有汇总表。
详见[骨干网实验说明](examples/hybrid-buffer/backbone-tests/README.md)。

## 8.5 批量运行

```bash
./run-star-sim-basic.sh
```

它会批量运行：

- `star-sim-basic-01`
- `star-sim-basic-02`
- `star-sim-basic-03`

并遍历：

- `DT`
- `DT-SPILL`
- `OCCAMY`
- `BBM`

## 9. 阅读代码建议

如果你的目标是快速搞清楚“路由器到底怎么工作”，建议按下面顺序读：

1. `src/traffic-control/model/traffic-manager.h`
2. `src/traffic-control/model/traffic-manager.cc`
3. `src/traffic-control/model/traffic-manager-config.*`
4. `src/traffic-control/model/on-chip-buffer.*`
5. `src/traffic-control/model/off-chip-buffer.*`
6. `src/traffic-control/model/virtual-output-queue.*`
7. `src/traffic-control/model/hybrid-virtual-output-queue.*`
8. `src/traffic-control/model/unified-virtual-output-queue.*`
9. `src/traffic-control/model/DT-admission-control.*`
10. `src/traffic-control/model/DT-eviction-control.*`
11. `src/traffic-control/model/output-queue-manager.*`
12. `src/traffic-control/model/credit-scheduler.*`
13. `src/traffic-control/helper/traffic-manager-helper.*`
14. `examples/hybrid-buffer/helper/star-sim-base.*`
15. `examples/hybrid-buffer/helper/star-sim-helper.*`
16. `examples/hybrid-buffer/star-sim-tests/star-sim-test-01.cc`

这样读的好处是：

- 先抓住总控 `TrafficManager`
- 再理解 SRAM/DRAM/VOQ 和 policy
- 最后再看实验层如何把这些模块接起来

## 10. 一句话总结

这个项目实现的不是“单纯扩大 buffer 的 ns-3 队列”，而是一个相对完整的 router traffic manager：

- 包先被分类到 `port x priority` 的 VOQ
- `AdmissionControl` 决定它进入 SRAM、DRAM 还是丢弃
- `EvictionControl` 决定何时把热队列从 SRAM 挪到 DRAM
- `CreditScheduler + OutputQueueManager` 决定何时从哪些 VOQ 拉包到出口
- `OffChipBuffer + MemorySystem` 负责模拟片外 HBM/DRAM 的异步读写代价

如果你后续要改路由器逻辑，通常优先看的就是：

- `traffic-manager.*`
- `DT-admission-control.*`
- `DT-eviction-control.*`
- `hybrid-virtual-output-queue.*`
- `off-chip-buffer.*`
- `traffic-manager-helper.*`

## 11. Leaf-Spine 与 RDMA 流量

前面的章节主要描述的是“交换机侧的 hybrid-buffer traffic manager”。这个分支在此基础上又额外接入了：

- 服务器侧 RDMA 发包栈
- `leaf-spine` 拓扑实验框架
- 用 CSV 显式定义的 RDMA workload

如果你的问题是“RDMA 是怎么接进这个项目的”以及“leaf-spine 里 RDMA 流量到底怎么跑起来的”，建议直接看下面这条主线。

## 11.1 先看哪些文件

建议按下面顺序读：

1. `examples/hybrid-buffer/leaf-spine-tests/hybrid-buffer-test-leaf-spine-tc1-01.cc`
2. `examples/hybrid-buffer/helper/leaf-spine-sim-helper.*`
3. `src/applications/helper/rdma-client-helper.*`
4. `src/applications/model/rdma-client.*`
5. `src/point-to-point/model/rdma-driver.*`
6. `src/point-to-point/model/rdma-hw.*`
7. `src/point-to-point/model/qbb-net-device.*`

它们分别对应：

- `tc1-01`：leaf-spine RDMA 实验入口
- `leaf-spine-sim-helper`：负责拓扑、交换机、RDMA workload 和 tracing 的总装配
- `rdma-client`：把“一条流”变成一个会在仿真开始时创建 QP 的应用
- `rdma-driver` / `rdma-hw`：负责 QP、ACK/NACK、NIC 发包与收包
- `qbb-net-device`：RDMA 所依赖的主机侧 Qbb NIC

## 11.2 RDMA 是怎么接入当前项目的

这个分支并没有把 RDMA 逻辑塞进 `TrafficManager` 内部，而是采用了“主机侧 RDMA + 交换机侧继续走原 traffic manager”的接法。

也就是说：

- 服务器节点安装 `RdmaHw` 和 `RdmaDriver`
- 交换机节点仍然安装 `TrafficManager`
- RDMA 只改变“谁在主机上发包、如何生成 ACK/NACK、如何维护 QP”
- 包进入 leaf/spine 交换机以后，仍然按照原来的 queue disc 和 VOQ 逻辑处理

因此可以把这个分支理解为：

```text
server: RdmaClient -> RdmaDriver -> RdmaHw -> QbbNetDevice
switch: TrafficControlLayer -> QueueDisc -> TrafficManager -> VOQ/SRAM/DRAM
```

## 11.3 Leaf-Spine 拓扑里哪些节点有 RDMA 栈

入口在 `LeafSpineSimHelper::CreateTopology()`。

这个 helper 会创建三类节点：

- `m_servers`
- `m_leaves`
- `m_spines`

链路类型分成两类：

- `server <-> leaf`：使用 `QbbHelper`
- `leaf <-> spine`：使用普通 `PointToPointHelper`

这点很关键，因为它决定了只有服务器侧具备 RDMA 所依赖的 `QbbNetDevice`。

在 `CreateTopology()` 里，给所有节点装完 IP 协议栈后，会继续调用：

- `InstallRdmaHostStack()`

这个函数只遍历 `m_servers`，并且会检查该 server 上是否存在 `QbbNetDevice`。随后它在每个 server 上聚合：

- `RdmaHw`
- `RdmaDriver`

并调用 `rdmaDriver->Init()`，把 `RdmaHw` 和本机的 Qbb NIC 绑定起来。

因此：

- server 有 `RdmaHw + RdmaDriver + QbbNetDevice`
- leaf / spine 没有 RDMA 栈，只负责转发和 buffer management

## 11.4 RDMA 路由表是怎么准备的

`CreateTopology()` 的最后还会调用：

- `PopulateRdmaRoutingTables()`

它会对每个 server 执行两件事：

1. 找出该节点上的 Qbb NIC 对应的设备索引
2. 为“所有其他 server 的 IP 地址”写入 `dst IP -> 本机 Qbb NIC` 的映射

这里写入的是 `RdmaHw` 自己维护的发送查表，而不是交换机上的 IP 转发表。

这意味着：

- RDMA 发送端知道“往哪个本机 NIC 发”
- 网络内部的逐跳转发仍然由 ns-3 的 IPv4 routing 完成

## 11.5 RDMA workload 是怎么配置进来的

当前 leaf-spine RDMA 入口是：

- `examples/hybrid-buffer/leaf-spine-tests/hybrid-buffer-test-leaf-spine-tc1-01.cc`

它增加了一个命令行参数：

- `--RdmaFlowFile`

当这个参数非空时，会调用：

```cpp
simHelper.ConfigRdmaTraffic(rdmaFlowFile);
```

`ConfigRdmaTraffic()` 做了几件事：

1. 把默认的 CDF 流量开关关掉
   - `m_normalLoad = 0`
   - `m_burstLoad = 0`
2. 读取 RDMA CSV 文件
3. 初始化 RDMA 默认参数
   - `PG = 0`
   - `BaseRtt = GetRtt()`
   - `StopTime = m_stopTime`
   - 起始端口号从 `20000` 开始

这里的设计很明确：

- CDF 流量是 helper 自己生成的“背景工作负载”
- RDMA CSV 是“显式指定每条流”的工作负载
- 一旦选择 RDMA CSV，就不再同时生成默认 CDF 流

## 11.6 RDMA CSV 格式

`LoadRdmaFlowsFromCsv()` 要求 CSV 表头必须严格等于：

```text
src_server_id,dst_server_id,size_bytes,start_time_ns
```

每一行表示一条 RDMA 流，字段含义是：

- `src_server_id`：发送端 server 编号
- `dst_server_id`：接收端 server 编号
- `size_bytes`：总流大小
- `start_time_ns`：应用启动时间，单位是 ns

helper 会做几项基本校验：

- `size_bytes > 0`
- `src_server_id != dst_server_id`
- `src/dst` 必须落在 server 编号范围内

仓库里已经带了一个示例文件：

- `examples/hybrid-buffer/leaf-spine-tests/hybrid-buffer-test-leaf-spine-tc1-01-rdma.csv`

内容形态大概是：

```text
src_server_id,dst_server_id,size_bytes,start_time_ns
0,4,1048576,1000000
1,4,1048576,1500000
8,4,1048576,2000000
...
```

## 11.7 一条 RDMA 流是如何变成 QP 的

真正创建应用的入口在：

- `LeafSpineSimHelper::CreateRdmaTraffic()`

这个函数会遍历 `m_rdmaFlows`，对每条流：

1. 找到源 server 上的 `RdmaDriver`
2. 分配一对唯一的 `sport/dport`
3. 计算默认窗口 `window`
   - 来自 `GetSafeDefaultRdmaWindow()`
   - 本质上按拓扑的瓶颈带宽和 RTT 估算 BDP
4. 构造 `RdmaClientHelper`
5. 在源 server 上安装 `RdmaClient`
6. 按 CSV 中的 `start_time_ns` 启动应用

`RdmaClient` 本身很薄，它在 `StartApplication()` 里只做一件事：

```text
GetNode()
  -> GetObject<RdmaDriver>()
  -> AddQueuePair(size, pg, sip, dip, sport, dport, win, baseRtt, ...)
```

也就是说，应用层不是自己逐包发送，而是在启动时告诉 `RdmaDriver`：

- 我要发多大
- 从哪个源 IP/端口发
- 发到哪个目标 IP/端口
- 使用哪个 PG
- 窗口和基础 RTT 是多少

随后真正的发送行为就交给 `RdmaHw` 和 QP 运行时去处理。

## 11.8 QP、NIC 和真正的发包链路

`RdmaDriver::AddQueuePair()` 会把参数继续转给 `RdmaHw::AddQueuePair()`。

在那里会发生几件关键事情：

1. 创建一个 `RdmaQueuePair`
2. 把流大小、窗口、基础 RTT、回调等状态挂到 QP 上
3. 根据 `dip` 在 `RdmaHw` 的表里选择本机要使用的 NIC
4. 把 QP 放进该 NIC 共享的 `RdmaQueuePairGroup`
5. 通知 `QbbNetDevice::NewQp()` 触发发送

之后数据发送就进入 `QbbNetDevice::DequeueAndTransmit()`：

- 如果设备上有 RDMA 栈，NIC 会优先从 `RdmaEgressQueue` 里挑选一个可发送的 QP
- 然后通过 `m_rdmaGetNxtPkt` 回调向 `RdmaHw::GetNxtPacket()` 拉一个包

`GetNxtPacket()` 生成的数据包头依次包括：

- `RdmaHeader`
- `UdpHeader`
- `Ipv4Header`
- `PppHeader`

其中：

- RDMA 数据包的 IPv4 protocol 是 `0x11`，也就是 UDP
- `RdmaHeader` 里记录了 `seq` 和 `pg`

从这里可以看出，当前项目里 RDMA 数据在网络中是“承载在 UDP/IP 上的专用格式包”，只是发送和收包逻辑由 `RdmaHw` 维护，而不是通用的 `UdpSocket`。

## 11.9 接收端如何回 ACK/NACK

当一个 server 上的 `QbbNetDevice` 收到非 TCP 包时，如果它装有 RDMA 栈，就不会把包继续上交普通 socket，而是直接调用：

- `m_rdmaReceiveCb(packet, ch)`

也就是进入 `RdmaHw::Receive()`。

对于 RDMA 数据包：

- `RdmaHw::ReceiveUdp()` 会根据 `(sip, dip, sport, dport, pg)` 查找或创建接收侧 `RdmaRxQueuePair`
- 更新按序接收状态
- 决定是否生成 ACK 或 NACK

ACK/NACK 的协议号分别是：

- `ACK = 0xFC`
- `NACK = 0xFD`

生成后的 ACK/NACK 不走普通数据队列，而是进入 `QbbNetDevice` 的高优先级队列：

- `RdmaEnqueueHighPrioQ()`

然后 NIC 会再次触发发送。

发送端在收到 ACK/NACK 后，`RdmaHw::ReceiveAck()` 会：

- 更新 `snd_una`
- 推进发送窗口
- 在流完成时触发 `QpComplete()`

`QpComplete()` 最终会：

- 触发 `RdmaDriver` 上的 `QpComplete` trace
- 调用应用完成回调
- 删除该 QP

## 11.10 RDMA 包进入 leaf/spine 交换机后会发生什么

这部分最容易混淆。

虽然源端包是由 RDMA 栈发出来的，但 leaf/spine 交换机并没有安装 `RdmaHw`。因此包一旦进入交换机，就重新回到原来的 traffic manager 主链路：

```text
Qbb/PointToPoint NetDevice
  -> TrafficControlLayer
  -> root qdisc classify
  -> 写入 tmDstPort / tmTrafficClass
  -> TrafficManager::CheckAdmission()
  -> 对应 VOQ
  -> SRAM / DRAM / credit scheduler / output queue
```

也就是说：

- RDMA 改变的是主机侧发包方式
- 交换机侧仍然使用 hybrid-buffer router 的 admission / VOQ / SRAM / DRAM / credit 机制

## 11.11 交换机如何给 RDMA 包分类

在 leaf-spine 拓扑里，交换机侧 queue disc 的默认配置在：

- `LeafSpineSimHelper::SetupRouterQueueDisc()`
- `LeafSpineSimHelper::SetupRouterPacketFilterDefault()`

端口上的 qdisc 结构仍然是：

- 根：`PrioQueueDisc`
- 子：多个 `OutputQueueDisc`

默认 packet filter 会把下面几类包统一分到 queue class `2`：

- 所有 UDP 数据包
- RDMA ACK（`0xFC`）
- RDMA NACK（`0xFD`）

而 `TrafficControlLayer` 在 enqueue 到交换机时，会根据 qdisc 分类结果写入：

- `tmDstPort`
- `tmTrafficClass`

随后 `TrafficManager::CheckAdmission()` 再用：

- `voqId = port * nTrafficClass + tc`

把包映射进对应 VOQ。

因此，当前默认实现下有一个很重要的区分：

- `RdmaHeader::PG` 默认是 `0`
- 交换机里看到的 `tmTrafficClass` 默认是 `2`

也就是说，RDMA 的 PG 目前并没有直接映射成 switch 的 traffic class；真正决定交换机优先级的是 `SetupRouterPacketFilterDefault()` 里的分类规则。

## 11.12 Leaf-Spine helper 在仿真生命周期里的位置

`SimHelper::Setup()` 的调用顺序是：

1. `CreateTopology()`
2. `PopulateRoutingTables()`
3. `SetupHostQueueDisc()`
4. `SetupRouterQueueDisc()`
5. `SetupRouterPacketFilter()`
6. `SetupSwitch()`
7. `AttachMemorySystem()`
8. `CreateTraffic()`
9. `SetupTracing()`

这说明：

- RDMA host stack 是在 `CreateTopology()` 阶段装好的
- 交换机 queue disc 和 `TrafficManager` 是在 `CreateTraffic()` 之前就已经准备好的
- 所以 RDMA 流一启动，发出的包就会直接落入已经配置好的 leaf/spine 交换机队列体系

## 11.13 如何运行一个 leaf-spine RDMA 示例

推荐直接使用仓库里已经接了 RDMA CSV 的例子：

```bash
./ns3 run "hybrid-buffer-test-leaf-spine-tc1-01 --RdmaFlowFile=examples/hybrid-buffer/leaf-spine-tests/hybrid-buffer-test-leaf-spine-tc1-01-rdma.csv"
```

这个程序会：

- 创建一个 `2 spine / 4 leaf / 每个 leaf 4 台 server` 的 leaf-spine 拓扑
- server-leaf 使用 `10Gbps` Qbb 边缘链路
- leaf-spine 使用 `40Gbps` core 链路
- 从 CSV 中读取 RDMA 流
- 在 leaf 和 spine 上安装 `TrafficManager`
- 输出 flow monitor 以及 hybrid-buffer tracing

当启用了 RDMA workload 后，helper 还会额外输出一份 FCT 文件：

- `rdma-fct-test-tc1-01.csv`

列格式为：

```text
completion_time_ns,start_time_ns,src_ip,dst_ip,src_port,dst_port,pg,size_bytes,fct_ns
```

这份文件是通过 `RdmaDriver` 的 `QpComplete` trace 接出来的，用来记录每条 RDMA 流的完成时间。

注意：

- `EnableTracing` 这个命令行参数控制的是 buffer/VOQ/throughput 这些高频 trace
- `rdma-fct-*.csv` 是在 `CreateRdmaTraffic()` 中直接创建的，只要启用了 RDMA 流就会生成

## 11.14 一句话总结这个分支里的 RDMA 路径

可以把当前实现总结为：

1. `tc1-01` 通过 `--RdmaFlowFile` 把 RDMA CSV 工作负载交给 `LeafSpineSimHelper`
2. helper 在 server 上安装 `RdmaHw + RdmaDriver`，并准备 RDMA 路由表
3. 每条 CSV 流在启动时由 `RdmaClient` 创建一个 QP
4. QP 通过 `QbbNetDevice` 生成并发送带 `RdmaHeader` 的 UDP/IP 数据包
5. 接收端 `RdmaHw` 维护接收状态并回 ACK/NACK
6. 中间 leaf/spine 交换机并不理解 QP，而是继续按原有 `TrafficManager` 流程处理这些包

所以这个分支的本质不是“把 traffic manager 改造成 RDMA 交换机协议栈”，而是：

- 在主机侧接入 RDMA 发包/收包模型
- 在网络侧复用已有的 hybrid-buffer leaf-spine 交换机模型
- 让 RDMA 流量穿过同一套 SRAM/DRAM/VOQ/credit 管线

## 11.15 RDMA client/server 如何通信，以及它和默认 UDP/TCP 的区别

这里首先要澄清一个概念：

- 这个分支里有 `RdmaClient`
- 但没有一个和 `PacketSink` 对应的独立 `RdmaServer` 应用

RDMA 的接收端不是普通应用，而是目标主机上的：

- `RdmaHw`
- `RdmaRxQueuePair`

因此，这套 RDMA 通信更准确地说是：

```text
RdmaClient
  -> RdmaDriver
  -> RdmaHw
  -> QbbNetDevice
  -> 网络
  -> 对端 QbbNetDevice
  -> 对端 RdmaHw / RdmaRxQueuePair
  -> ACK/NACK 返回
  -> 源端 RdmaHw 更新 QP
```

### 11.15.1 RDMA client 是怎么发起通信的

`RdmaClient::StartApplication()` 不会创建 socket，也不会直接调用 `Send()` 发包。

它真正做的事情是：

1. 拿到本机的 `RdmaDriver`
2. 调用 `AddQueuePair()`
3. 用 `size / sip / dip / sport / dport / pg / win / baseRtt` 创建一个发送 QP

因此，`RdmaClient` 更像是“流描述符的提交者”，而不是传统意义上的 socket sender。

### 11.15.2 接收端为什么不需要单独的 server app

普通 UDP/TCP 流量通常要在接收端安装：

- `PacketSink`
- 或其他 socket server

但 RDMA 这里不需要。

原因是：

- server 节点在 `InstallRdmaHostStack()` 阶段已经安装了 `RdmaHw + RdmaDriver`
- 收到 RDMA 数据包后，`QbbNetDevice` 不会把它交给普通 socket
- 而是直接调用 `m_rdmaReceiveCb`，进入 `RdmaHw::Receive()`

随后 `RdmaHw::ReceiveUdp()` 会：

- 按 `(sip, dip, sport, dport, pg)` 查找或创建接收侧 `RdmaRxQueuePair`
- 更新接收序号
- 根据结果生成 ACK 或 NACK

所以这个分支里的“RDMA server”本质上是 NIC 侧的接收状态机，而不是应用层 server。

### 11.15.3 RDMA 数据包和 ACK/NACK 是怎么走的

源端 QP 创建后，`QbbNetDevice::DequeueAndTransmit()` 会优先从 RDMA egress queue 中挑一个可发送的 QP，然后通过回调向 `RdmaHw::GetNxtPacket()` 拉包。

`GetNxtPacket()` 生成的数据包头包括：

- `RdmaHeader`
- `UdpHeader`
- `Ipv4Header`
- `PppHeader`

也就是说，线上看到的 RDMA 数据包外层仍然是 UDP/IP。

但是接收端不会把它交给 `UdpSocket`。在有 RDMA 栈的主机上：

- 非 TCP 包会被 `QbbNetDevice` 直接转交给 `RdmaHw`
- `RdmaHw::ReceiveUdp()` 决定是否生成 ACK / NACK
- ACK/NACK 会直接进入 `QbbNetDevice` 的高优先级队列返回

发送端收到 ACK/NACK 后，`RdmaHw::ReceiveAck()` 会：

- 更新 `snd_una`
- 推进发送窗口
- 在流完成时触发 `QpComplete()`

### 11.15.4 和默认 UDP/TCP 通信逻辑的核心区别

这个仓库里默认的非 RDMA 流量，主要是在 `CreateNormalTraffic()` 里通过：

- `BulkSendHelper + PacketSinkHelper` 走 TCP
- `OnOffHelper + PacketSinkHelper` 走 UDP

因此，默认 UDP/TCP 的主路径是：

```text
App
  -> Socket
  -> Tcp/UdpL4Protocol
  -> IPv4
  -> NetDevice
  -> 网络
  -> 对端 IPv4
  -> Tcp/UdpL4Protocol
  -> 对端 Socket
  -> Sink App
```

而 RDMA 的主路径是：

```text
RdmaClient
  -> RdmaDriver
  -> RdmaHw/QP
  -> QbbNetDevice RDMA queue
  -> 网络
  -> 对端 QbbNetDevice
  -> 对端 RdmaHw/RxQp
```

两者最关键的区别可以总结为：

- 是否走 socket API
  - UDP/TCP：走 `Socket`、`TcpSocketFactory`、`UdpSocketFactory`
  - RDMA：不走 socket，直接走 `RdmaDriver` / `RdmaHw`

- 接收端是否是应用
  - UDP/TCP：需要 `PacketSink` 之类的接收应用
  - RDMA：没有独立 server app，接收端是 `RdmaHw`

- ACK 由谁维护
  - TCP：由 TCP 协议栈维护 ACK
  - UDP：默认无 ACK
  - RDMA：由 `RdmaHw` 生成和处理 ACK/NACK

- 发包调度是谁驱动
  - UDP/TCP：应用通过 socket 把包推入协议栈
  - RDMA：NIC 从 QP 中主动拉包发送

- 外层虽然是 UDP/IP，但不等于走默认 UDP 逻辑
  - RDMA 数据包的 IPv4 protocol 是 `0x11`
  - 但在 RDMA 主机上，这类包在 `QbbNetDevice` 就被截获并交给 `RdmaHw`
  - 因此它不是 ns-3 默认的 `UdpSocket` 收发路径

### 11.15.5 一句话理解

这个分支里的 RDMA 不是“用 `UdpSocket` 模拟一个应用层 RDMA 协议”，而是：

- 用 UDP/IP 头承载 RDMA 数据包
- 但把发送窗口、接收状态、ACK/NACK、QP 生命周期都放在 NIC 侧的 `RdmaHw` 中维护

所以它和默认 UDP/TCP 最大的不同在于：

- 默认 UDP/TCP 是“应用/Socket 驱动”
- 这里的 RDMA 是“QP/NIC 驱动”

## 11.16 RDMA 协议栈发出的包，和默认 UDP/TCP 包在格式上的区别

如果只看“线上经过链路的包格式”，这几类包都有一个共同点：

- 在这个项目的 `QbbNetDevice` / `PointToPointNetDevice` 链路上，最外层都会再包一层 `PPP` 头
- 再往里通常是 `IPv4`

真正的区别主要发生在：

- IPv4 的 `protocol` 字段
- L4 头部之后到底是普通应用 payload，还是 RDMA 自定义头
- ACK/NACK 是不是复用同一种 L4 头格式

### 11.16.1 RDMA 数据包的格式

`RdmaHw::GetNxtPacket()` 构造 RDMA 数据包的顺序是：

```text
payload
  -> RdmaHeader
  -> UdpHeader
  -> Ipv4Header(protocol = 0x11)
  -> PppHeader
```

也就是说，从接收端解析视角看，RDMA 数据包的格式可以写成：

```text
PPP | IPv4(proto=UDP/0x11) | UDP | RdmaHeader | payload
```

这里的 `RdmaHeader` 是 RDMA 相对默认 UDP 最大的区别。它至少包含：

- `seq`
- `pg`
- `IntHeader`

其序列化大小是：

- `6 + IntHeader::GetStaticSize()`

所以 RDMA 数据包虽然外层使用了 UDP/IP，但在 UDP 头后面并不是“普通应用 payload”，而是先塞了一个 RDMA 专用头。

### 11.16.2 RDMA ACK / NACK 控制包的格式，以及独立 CNP 格式

RDMA 的控制包和数据包又不一样。

在 `RdmaHw::ReceiveUdp()` 里，接收端生成 ACK/NACK 时，构造顺序是：

```text
qbbHeader
  -> Ipv4Header(protocol = 0xFC 或 0xFD)
  -> PppHeader
```

所以 ACK/NACK 的解析格式是：

```text
PPP | IPv4(proto=0xFC/0xFD) | qbbHeader
```

其中：

- `ACK = 0xFC`
- `NACK = 0xFD`

`qbbHeader` 里主要带：

- `pg`
- `seq`
- `sport`
- `dport`
- `flags`
- `IntHeader`

因此，ACK/NACK 并不复用 UDP 头或 TCP 头，而是单独定义了一套：

- 自己的 IPv4 protocol number
- 自己的控制头 `qbbHeader`

#### ACK/NACK 的逐字段格式

如果只看 ACK/NACK 本身，它在线路上的格式是：

```text
PPP | IPv4(proto=0xFC/0xFD) | qbbHeader
```

其中：

- `0xFC = ACK`
- `0xFD = NACK`

`qbbHeader` 的字段顺序在序列化时是固定的：

```text
sport(2B) | dport(2B) | flags(2B) | pg(2B) | seq(4B) | IntHeader(optional)
```

所以：

- 不带 `IntHeader` 时，`qbbHeader = 12B`
- 带 `IntHeader` 时，`qbbHeader = 12B + IntHeader::GetStaticSize()`

整个 ACK/NACK 包的总头长就是：

- 不带 `IntHeader`：`PPP 14B + IPv4 20B + qbbHeader 12B = 46B`
- 带 `IntHeader`：`46B + IntHeader::GetStaticSize()`

这些字段在生成 ACK/NACK 时是这样填的：

- `sport = 原数据包的 dport`
- `dport = 原数据包的 sport`
- `pg = 原数据包的 pg`
- `seq = ReceiverNextExpectedSeq`
- `flags` 默认是 `0`
- 如果收到的数据包带 ECN 标记，则把 `flags` 的 `CNP` 位置 `1`
- `IntHeader` 则直接从入向数据包拷回去

所以这个 ACK/NACK 不是“确认某一个包号”，而是带着：

- 这条流是谁
- 接收端当前累计确认到哪里
- 是否顺带携带 ECN/CNP 拥塞反馈
- 是否顺带携带时间戳或 INT 遥测

一句话说，当前分支里的 RDMA ACK/NACK 是：

- 外层：`PPP + IPv4`
- 协议号：`0xFC` 或 `0xFD`
- 内层：`qbbHeader`
- 不走 UDP/TCP
- 由目的端 `RdmaHw::ReceiveUdp()` 直接生成

另外，代码里的 `CustomHeader` 还支持一种独立的 `CNP` 解析格式：

```text
PPP | IPv4(proto=0xFF) | CNP fields
```

这组 `CNP fields` 不是 `qbbHeader`，而是单独的 8B 字段：

- `qIndex`
- `fid`
- `ecnBits`
- `qfb`
- `total`

从这条分支当前能直接看到的接收逻辑来看，ECN 拥塞反馈更常见的是走 `ACK/NACK` 里的
`qbbHeader.flags` 置位 `CNP` 标志位，而不是单独再发一类 `0xFF` 控制包；但协议解析器和
`RdmaHw::ReceiveCnp()` 仍然保留了独立 `CNP` 的处理入口。

### 11.16.3 默认 UDP 包的格式

默认 UDP 流量是通过：

- `OnOffHelper`
- `UdpSocketFactory`
- `PacketSinkHelper`

走标准 socket 协议栈发出来的。

在链路上可以把它看成：

```text
PPP | IPv4(proto=UDP/0x11) | UDP | application payload
```

和 RDMA 数据包相比，默认 UDP 的关键特点是：

- UDP 头后面直接就是应用 payload
- 没有额外的 `RdmaHeader`
- 默认也没有 ACK/NACK 控制包

### 11.16.4 默认 TCP 包的格式

默认 TCP 流量通过：

- `BulkSendHelper`
- `TcpSocketFactory`
- `PacketSinkHelper`

走 ns-3 的标准 TCP/IP 协议栈。

在线路上的典型格式是：

```text
PPP | IPv4(proto=TCP/0x06) | TCP | application payload
```

和 RDMA 相比，默认 TCP 的特点是：

- IPv4 protocol 是 `0x06`
- 使用标准 `TcpHeader`
- ACK、序号、窗口等都在 TCP 头和 TCP 协议栈里维护
- 不会额外插入 `RdmaHeader`

### 11.16.5 三者的直接对照

- RDMA 数据包
  - `PPP | IPv4(0x11) | UDP | RdmaHeader | payload`

- RDMA ACK/NACK
  - `PPP | IPv4(0xFC / 0xFD) | qbbHeader`

- 独立 CNP
  - `PPP | IPv4(0xFF) | CNP fields`

- 默认 UDP
  - `PPP | IPv4(0x11) | UDP | payload`

- 默认 TCP
  - `PPP | IPv4(0x06) | TCP | payload`

因此，RDMA 和默认 UDP 最容易混淆的点是：

- 它们的数据包外层都长得像 `IPv4 + UDP`

但真正的区别是：

- RDMA 在 UDP 后面多了一层 `RdmaHeader`
- 接收端也不是交给 `UdpSocket`，而是交给 `RdmaHw`

而 RDMA 和 TCP 的差异则更明显：

- RDMA 数据包不是 `TCPHeader`
- RDMA 的 ACK/NACK 也不是 TCP ACK
- TCP 用一个统一的 TCP 包格式同时承载数据和确认语义
- RDMA 则把数据包和控制包拆成了两类格式

### 11.16.6 一句话理解

可以把它记成：

- 默认 UDP：`UDP 之后直接是应用数据`
- 默认 TCP：`TCP 之后直接是应用数据`
- RDMA 数据包：`UDP 之后先是 RdmaHeader，再是数据`
- RDMA ACK/NACK：`根本不是 UDP/TCP，而是 IPv4 + qbbHeader`
- 独立 CNP：`也是专用控制包，但它不是 qbbHeader，而是单独 8B 的 CNP fields`

### 11.16.7 具体包头大小

如果按代码里的 `GetSerializedSize()` 和静态常量来算，各种头部大小如下。

固定大小部分：

- `PppHeader = 14B`
- `Ipv4Header = 20B`
- `UdpHeader = 8B`
- `RdmaHeader = 6B + IntHeader::GetStaticSize()`
- `qbbHeader = 12B + IntHeader::GetStaticSize()`
- `TcpHeader = 20B + TCP options`

其中 `IntHeader::GetStaticSize()` 取决于模式：

- `NONE = 0B`
- `TS = 8B`
- `PINT = 1B` 或 `2B`
- `NORMAL = 42B`
  - 因为 `maxHop = 5`
  - 每个 `IntHop` 占 `8B`
  - 再加 `nhop` 的 `2B`

当前代码里的默认初始化是：

- `IntHeader::mode = NONE`
- `IntHeader::pint_bytes = 2`

所以在“不额外开启 INT”的默认情况下：

- `RdmaHeader = 6B`
- `qbbHeader = 12B`

由此可以直接得到几类常见包的总头长：

- RDMA 数据包
  - `PPP + IPv4 + UDP + RdmaHeader`
  - `14 + 20 + 8 + 6 = 48B`
  - 如果 `IntHeader` 不为 `NONE`，则再额外加上对应的 `IntHeader` 大小

- RDMA ACK/NACK
  - `PPP + IPv4 + qbbHeader`
  - `14 + 20 + 12 = 46B`
  - 如果 `IntHeader` 不为 `NONE`，同样再额外加上 `IntHeader` 大小

- 独立 CNP
  - `PPP + IPv4 + 8B CNP fields`
  - `14 + 20 + 8 = 42B`

- 默认 UDP 数据包
  - `PPP + IPv4 + UDP`
  - `14 + 20 + 8 = 42B`

- 默认 TCP 数据包
  - `PPP + IPv4 + TCP`
  - 最小头长是 `14 + 20 + 20 = 54B`
  - 如果 TCP 带选项，则还要继续增加

这个项目的 helper 在估算 TCP payload 时，默认使用：

- `DEFAULT_IPHDR_BYTES = 20`
- `DEFAULT_TCPHDR_BYTES = 20 + 12 = 32`

也就是说，它按“TCP 头带 12B 选项”来预算：

- `IP + TCP = 20 + 32 = 52B`
- 如果再算上链路层 `PPP`，就是 `14 + 20 + 32 = 66B`

因此要区分两种说法：

- 从协议实现的最小格式看，TCP 头最少是 `20B`
- 从这个项目 helper 的默认 payload 预算看，TCP 通常按 `32B` 头来估

### 11.16.8 这里的 `PppHeader` 相比原版 ns-3 做了什么修改

这里的 `PppHeader` 和原版 ns-3 相比，确实做了一个很关键的修改：它不再是原来只有 `2B`
协议号的 PPP 头，而是被扩成了一个总长 `14B` 的“类以太网”链路层头。

先说原版行为。这个仓库最早版本里的 `PppHeader` 实现是：

- `GetSerializedSize() = 2`
- `Serialize()` 只写 `m_protocol`
- `Deserialize()` 只读 `m_protocol`

也就是说，原版 ns-3 point-to-point 这里本质上只是把：

- `16bit PPP protocol number`

前插到包前面，用来标识上层是 IPv4 还是 IPv6。

而当前分支把它改成了：

- `GetSerializedSize()` 从 `2` 改成 `GetStaticSize()`
- 新增 `GetStaticSize() = 14`
- `Serialize()` 现在会写：
  - `2B protocol`
  - `8B zero padding`
  - `4B zero padding`
- `Deserialize()` 现在会：
  - 先读 `2B protocol`
  - 再跳过 `12B`

所以从线上格式看，现在的 `PppHeader` 实际上是：

```text
2B PPP protocol + 12B padding = 14B
```

头文件层面还有两个小改动：

- 新增 `static uint32_t GetStaticSize()`
- `GetProtocol()` 改成了 `const`

但真正有行为影响的，是从 `2B` 扩成 `14B` 这件事。

#### 为什么要这样改

从这条分支的其它代码可以直接看出，这个修改不是为了实现更完整的 PPP 协议，而是为了让整个
hybrid-buffer / QBB / RDMA 分支在解析和统计时，把链路层统一当成“14B 头”来处理。

最直接的证据有三处：

1. `CustomHeader::Serialize()` 在写 L2 头时明确写了：
   - `2B pppProto`
   - 再补 `12B`
   - 注释就是 “so total 14 bytes as Ethernet”

2. `CustomHeader::GetSerializedSize()` 只要包含 `L2_Header`，就直接：
   - `len += 14`

3. `CustomHeader::GetStaticWholeHeaderSize()` 也是按：
   - `14 + 20 + L4`
   来算整包头长

所以这条分支实际上是故意把 point-to-point 链路上的 PPP 头“伪装”成了一个 14B 的 L2 头，
让后面的：

- 自定义包解析器 `CustomHeader`
- trace 格式
- 包头大小估算
- RDMA / QBB / switch pipeline 的统一统计

都能用一套固定的 “L2 = 14B” 假设。

#### 这个修改没有改什么

虽然头长变了，但 `PointToPointNetDevice::AddHeader()` / `ProcessHeader()` 的调用方式没有变：

- 发送时还是只设置协议号，然后 `p->AddHeader(ppp)`
- 接收时还是 `RemoveHeader(ppp)`，再根据 `ppp.GetProtocol()` 恢复上层协议号

也就是说，它没有把 PPP 的协商、状态机或者额外控制字段实现出来；改动本质上只是：

- 保留原来的 `protocol` 语义
- 额外补 `12B padding`
- 让整个分支的链路层头长从 `2B` 变成 `14B`

一句话总结：

- 原版 ns-3 的 `PppHeader` 更像“2B 协议号封装”
- 这个分支把它改成了“14B 的伪以太网式 L2 头”
- 主要目的不是 PPP 功能增强，而是配合 `CustomHeader`、QBB、RDMA 和 trace 逻辑统一头长模型

## 11.17 RDMA 特有包头字段的含义和作用

如果只看“包格式”，很容易把这套 RDMA 实现误解成“UDP 里面多塞了一点数据”。实际上，
RDMA 相关的专有字段主要分成三层：

- 数据包里的 `RdmaHeader`
- ACK/NACK 控制包里的 `qbbHeader`
- 数据包或控制包里可选携带的 `IntHeader`

另外，代码还保留了独立 `CNP` 控制包的字段定义，但它和 `qbbHeader` 不是同一个头。

### 11.17.1 `RdmaHeader` 是数据包专用头

`RdmaHeader` 只出现在 RDMA 数据包里，放在 `UDP` 头后面。当前实现里它有两个固定字段：

- `seq`，4B
- `pg`，2B

外加一个可选的 `IntHeader`。

#### `seq`

`seq` 表示这一个 RDMA 数据包对应的发送序号。更准确地说，它表示这包 payload 在整条流中的
“起始字节序号”。

发送端怎么填：

- 发送端在 `RdmaHw::GetNxtPacket()` 里把 `qp->snd_nxt` 写进 `RdmaHeader.seq`
- 然后再根据本次发送的 payload 大小，把 `snd_nxt` 往后推进

接收端怎么用：

- 接收端在 `RdmaHw::ReceiveUdp()` 里把收到的 `seq` 交给 `ReceiverCheckSeq()`
- 如果 `seq == ReceiverNextExpectedSeq`，说明这包正好是当前期望的下一段数据
- 如果 `seq > ReceiverNextExpectedSeq`，说明中间有洞，接收端会回 `NACK`
- 如果 `seq < ReceiverNextExpectedSeq`，说明这是重复包

它的作用：

- 维护接收端的顺序接收状态
- 决定回 `ACK` 还是 `NACK`
- 让发送端知道哪一段数据已经被累计确认

这里的 `seq` 不是 TCP 那种由内核 TCP 栈维护的序号，而是这套 RDMA 栈自己维护的一套发送进度。

#### `pg`

`pg` 可以理解成这条 RDMA 流所属的 `Packet Group` / `Priority Group` 编号。这个字段不是给
交换机 `TrafficManager` 直接分类用的，而是 RDMA 主机侧自己用来标识这条流属于哪个 RDMA 队列组。

它的作用主要有三类：

- 参与 QP 查找键
- 参与 NIC 侧的暂停 / 恢复和调度
- 在 ACK/NACK 里原样带回源端，保证反馈能回到正确的 QP

代码里可以直接看到：

- 发送端把 `qp->m_pg` 写进 `RdmaHeader.pg`
- 接收端创建 `RxQp` 时，把 `pg` 记进 `m_ecn_source.qIndex`
- 源端收到 ACK/NACK 后，也会拿 `ack.pg` 去查回对应的 `RdmaQueuePair`

要特别区分：

- `pg` 是主机 RDMA 栈自己的流/队列分组标识
- 交换机里最终看到的 `tmTrafficClass` 是另外一回事
- 这个分支默认会把 RDMA 的 UDP 数据包和 ACK/NACK 分类到交换机 `traffic class 2`

### 11.17.2 `qbbHeader` 是 ACK/NACK 控制包专用头

`qbbHeader` 出现在 `IPv4 protocol = 0xFC / 0xFD` 的 ACK/NACK 控制包里。它的固定字段是：

- `sport`，2B
- `dport`，2B
- `flags`，2B
- `pg`，2B
- `seq`，4B

外加一个可选的 `IntHeader`。

#### `sport` 和 `dport`

这两个端口号不是普通 UDP/TCP socket 的收发语义，而是 RDMA 栈用来把控制反馈准确送回原始流。

接收端生成 ACK/NACK 时会把方向反过来：

- `sport = 原数据包的 dport`
- `dport = 原数据包的 sport`

这样源端收到控制包后，就能结合：

- 源 IP
- `dport`
- `pg`

把这条反馈查回正确的发送侧 QP。

#### `flags`

`flags` 是 ACK/NACK 控制语义的扩展位图。当前代码里明确使用的只有一个标志位：

- `FLAG_CNP = 0`

它的含义是“这次反馈里带有拥塞通知”。当前分支里，接收端在看到入向 RDMA 数据包带有 ECN 标记时，
会在返回的 ACK/NACK 上调用 `SetCnp()`，也就是把 `flags` 的第 0 位置 1。

源端收到 ACK/NACK 后：

- `ReceiveAck()` 会先把 `flags` 里的 `CNP` 位取出来
- 然后不同拥塞控制算法分别消费它
- `DCQCN` 会把它当成拥塞信号触发降速
- `DCTCP` 也会把它当作一次 ECN 反馈来更新 `alpha`

所以这里的 `flags` 不是“附加信息”，它直接影响源端速率控制。

#### `pg`

ACK/NACK 里的 `pg` 是把原始数据流的 `pg` 带回来。它的主要作用不是表达拥塞状态，而是保证：

- 反馈不会串到别的 QP
- 源端能按 `(对端 IP, 端口, pg)` 精确找到对应流

#### `seq`

ACK/NACK 里的 `seq` 不再表示“这包控制包自己的编号”，而是表示接收端当前的
`ReceiverNextExpectedSeq`。

也就是说，它本质上是一个累计确认点：

- ACK 表示“到这个字节之前的数据，我都已经连续收到了”
- NACK 表示“我现在期望的仍然是这个字节，你前面有洞”

源端收到之后会：

- 用它推进 `snd_una`
- 如果是 `NACK`，还会调用 `RecoverQueue()`，把 `snd_nxt` 拉回 `snd_una`

因此，这里的 `seq` 是整条 RDMA 流重传和窗口推进的核心反馈字段。

### 11.17.3 `IntHeader` 是可选的 RDMA 遥测 / 反馈头

`IntHeader` 不是 RDMA 数据语义本身的一部分，但它是这套 RDMA 拥塞控制实现的重要载体。
它既可以挂在 `RdmaHeader` 后面，也可以挂在 `qbbHeader` 后面。

当前代码支持四种模式：

- `NONE`
- `TS`
- `PINT`
- `NORMAL`

而默认值是：

- `IntHeader::mode = NONE`

也就是说，默认运行时这些字段通常并不会真的出现在包上，只有显式启用对应模式时才会序列化。

#### `TS` 模式

`TS` 模式下，`IntHeader` 里只有一个字段：

- `ts`，8B 时间戳

发送端在构造 `RdmaHeader` 时，如果当前模式是 `TS`，会直接把 `Simulator::Now()` 的时间步写进去。

它的作用主要是给 `TIMELY` 这类基于 RTT 的算法用：

- 接收端把这个 `IntHeader` 原样拷回 ACK/NACK
- 源端收到 ACK 后，用 `Now - ack.ih.ts` 估算 RTT

所以 `TS` 模式的核心用途是 RTT 采样。

#### `PINT` 模式

`PINT` 模式下，`IntHeader` 里承载的是一个量化后的 `power` 值：

- `1B` 或 `2B`

它的作用是给 `HPCC-PINT` 用更小的开销传回拥塞强度的近似值。源端收到 ACK 后，会调用
`GetPower()` 取出这个值，再解码为利用率 / 拥塞程度估计。

所以 `PINT` 的特点是：

- 字段很短
- 反馈粗粒度
- 目标是降低遥测开销

#### `NORMAL` 模式

`NORMAL` 模式下，`IntHeader` 里装的是一个按 hop 堆叠的遥测数组：

- `hop[5]`
- `nhop`

其中每个 `IntHop` 都压缩编码了四类信息：

- `lineRate`：该 hop 的链路速率
- `time`：该 hop 记录反馈时的本地时间片
- `bytes`：累计发送字节计数
- `qlen`：队列长度

它们不是按原始大整数直接存，而是经过量化压缩：

- `time` 用 24bit
- `bytes` 用 20bit，并按 `128B * multi` 为单位缩放
- `qlen` 用 17bit，并按 `80B * multi` 为单位缩放
- `lineRate` 用很小的编码空间映射到预定义速率表

`nhop` 表示当前头里到底有几个有效 hop。

这组字段的作用是让源端在 ACK 上拿到一路交换机的排队 / 发包信息，再据此估算瓶颈利用率。
在 `HPCC` 模式下，代码会读取：

- `GetQlen()`
- `GetBytesDelta()`
- `GetTimeDelta()`
- `GetLineRate()`

然后计算每一跳的利用率，再决定新的发送速率。

一句话说，`NORMAL` 模式的 `IntHeader` 是“多跳队列遥测”，不是简单的时间戳。

### 11.17.4 独立 `CNP` 字段

除了 `qbbHeader.flags` 里的 `CNP` 位，这套实现还保留了独立 `CNP` 包的字段解析。它的字段是：

- `qIndex`，1B
- `fid`，2B
- `ecnBits`，1B
- `qfb`，2B
- `total`，2B

它们的含义分别可以理解为：

- `qIndex`：这条拥塞反馈对应哪个 RDMA 队列 / `pg`
- `fid`：流标识，当前接收代码里把它当作对应流的 UDP 源端口
- `ecnBits`：观察到的 ECN 标记值
- `qfb`：反馈窗口内被标记的次数
- `total`：反馈窗口内观测到的总包数

不过从当前分支实际能看到的接收逻辑来看：

- `ReceiveCnp()` 真正立即消费的是 `qIndex` 和 `fid`
- `ecnBits`、`qfb`、`total` 已经被解析出来，但在这里暂时没有继续向后使用

所以这组字段更像是“独立 QCN/CNP 通道”的保留设计，而当前 leaf-spine 路径里更直接生效的拥塞位，
通常还是 `ACK/NACK.flags` 里的 `CNP` 标志。

### 11.17.5 最后把这些字段串起来

如果只看最关键的作用，可以把 RDMA 专有字段记成下面这张表：

- `RdmaHeader.seq`：数据包的起始字节序号，用来做顺序检查和累计确认
- `RdmaHeader.pg`：RDMA 流 / 队列组编号，用来定位正确的 QP
- `qbbHeader.seq`：接收端当前期望的下一个字节序号，本质上是累计 ACK 点
- `qbbHeader.flags`：额外控制位，当前最重要的是 `CNP`
- `qbbHeader.sport/dport`：把控制反馈准确路由回原始发送流
- `IntHeader.ts`：时间戳反馈，给 TIMELY 算 RTT
- `IntHeader.power`：量化拥塞强度，给 HPCC-PINT 用
- `IntHeader.hop[]`：每跳链路速率 / 队列 / 字节计数 / 时间，给 HPCC 用

因此，RDMA 特有头字段的核心价值不是“让包看起来不一样”，而是让主机侧 RDMA 栈在不走 TCP 的前提下，
自己完成：

- 顺序跟踪
- 累计确认
- 重传触发
- 队列 / 流分组定位
- ECN/CNP 拥塞反馈
- RTT 或多跳遥测驱动的速率控制

## 11.18 RDMA 流量从发送到接收的完整路径

这一节不再只看“包格式”或者“某一个函数”，而是按 leaf-spine 场景的真实执行顺序，把一条 RDMA
流从 workload 配置、到源端发包、到交换机转发、到目的端回 ACK/NACK、再到源端完成流的整个路径串起来。

如果先记一个总调用链，可以记成：

```text
RdmaFlow CSV
  -> LeafSpineSimHelper::CreateRdmaTraffic()
  -> RdmaClient::StartApplication()
  -> RdmaDriver::AddQueuePair()
  -> RdmaHw::AddQueuePair()
  -> QbbNetDevice::NewQp()
  -> QbbNetDevice::DequeueAndTransmit()
  -> RdmaHw::GetNxtPacket()
  -> 交换机 IPv4 转发 + TrafficControlLayer::Send() + TrafficManager
  -> 目的端 QbbNetDevice::Receive()
  -> RdmaHw::ReceiveUdp()
  -> 目的端生成 ACK/NACK
  -> 源端 RdmaHw::ReceiveAck()
  -> QpComplete()
```

### 11.18.1 先从实验入口看起

leaf-spine RDMA 示例的入口是：

- `examples/hybrid-buffer/leaf-spine-tests/hybrid-buffer-test-leaf-spine-tc1-01.cc`

主函数里和 RDMA 相关的关键逻辑是：

1. 解析 `--RdmaFlowFile`
2. 调用 `simHelper.ConfigRdmaTraffic(rdmaFlowFile)`
3. 最后调用 `simHelper.Run()`

所以对这个场景来说，“一条 RDMA 流”最早不是从应用代码里手写出来的，而是先从 CSV 被读到
`LeafSpineSimHelper` 的 `m_rdmaFlows` 里。

### 11.18.2 helper 的整体生命周期

`SimHelper::Run()` 先调用 `Setup()`，而 `Setup()` 的顺序是：

```text
SetupSimulator()
  -> CreateTopology()
  -> PopulateRoutingTables()
  -> SetupHostQueueDisc()
  -> SetupRouterQueueDisc()
  -> SetupRouterPacketFilter()
  -> SetupSwitch()
  -> AttachMemorySystem()
  -> CreateTraffic()
  -> SetupTracing()
```

对 RDMA 而言，最关键的是：

- `CreateTopology()`：把 server / leaf / spine 和网络设备建出来
- `SetupRouterPacketFilter()`：给交换机装分类规则
- `SetupSwitch()`：给 leaf 和 spine 安装 `TrafficManager`
- `CreateTraffic()`：把 CSV 流真正变成 `RdmaClient`

### 11.18.3 建拓扑时，RDMA 栈是怎么装到 server 上的

`LeafSpineSimHelper::CreateTopology()` 做了三件和 RDMA 直接相关的事：

1. `server-leaf` 链路使用 `QbbHelper`
2. `leaf-spine` 核心链路使用普通 `PointToPointHelper`
3. 给所有 server 安装 RDMA host stack

其中最关键的一点是：

- server 侧用的是 `QbbNetDevice`
- leaf / spine 侧没有 `RdmaHw`，它们只是普通 router 节点加 `TrafficManager`

`InstallRdmaHostStack()` 只遍历所有 server 节点。它会：

- 检查 server 至少有一个 `QbbNetDevice`
- 创建 `RdmaHw`
- 设置 `RdmaHw` 属性 `L2AckInterval = 1`
- 创建 `RdmaDriver`
- 把这两个对象 `Aggregate` 到 server 节点上
- 调用 `rdmaDriver->Init()`

`RdmaDriver::Init()` 继续做两件关键事：

- 扫描本机所有设备，把每个 `QbbNetDevice` 放进 `m_rdma->m_nic`
- 为每个 NIC 创建一个 `RdmaQueuePairGroup`

然后它会调用 `RdmaHw::Setup()`。这个函数把 RDMA 栈和 NIC 真正接起来：

- `dev->m_rdmaEQ->m_qpGrp = m_nic[i].qpGrp`
- `dev->m_rdmaReceiveCb = MakeCallback(&RdmaHw::Receive, this)`
- `dev->m_rdmaPktSent = MakeCallback(&RdmaHw::PktSent, this)`
- `dev->m_rdmaEQ->m_rdmaGetNxtPkt = MakeCallback(&RdmaHw::GetNxtPacket, this)`

也就是说，从这一刻开始：

- NIC 知道从哪个 `qpGrp` 里选 QP
- NIC 知道收到 RDMA 包后该交给谁
- NIC 知道需要发 RDMA 数据包时该向谁要“下一个包”

### 11.18.4 RDMA 路由表是怎么准备的

`CreateTopology()` 在分配完 IP 地址之后，会调用 `PopulateRdmaRoutingTables()`。

这里的 RDMA 路由表不是 ns-3 默认的 IPv4 路由表，而是 `RdmaHw` 自己维护的
`m_rtTable`。helper 的做法很简单：

- 对每个源 server
- 找到它本机的 `QbbNetDevice` 索引
- 对所有其他 server 的 IP 地址
- 调 `rdmaHw->AddTableEntry(dstAddress, rdmaNicIndex)`

所以在当前 leaf-spine 实现里，每个 server 的 RDMA 流量都会从本机唯一的 edge `QbbNetDevice`
发出去。

`RdmaHw::GetNicIdxOfQp()` 之后就是靠这个表来决定一条 QP 应该挂到哪个 NIC 上。

### 11.18.5 CSV 流量是如何变成 `RdmaClient` 的

`ConfigRdmaTraffic()` 会：

- 关闭 helper 默认的普通 CDF 流量生成
- 读取 `RdmaFlowFile`
- 设置 `m_enableRdmaTraffic`
- 重置 RDMA 端口分配器和 FCT trace 状态

真正把流实例化出来的是 `CreateRdmaTraffic()`。它对每条 CSV 流会做这些事：

1. 取源节点 `srcNode`
2. 取源节点上的 `RdmaDriver`
3. 如果这个源节点还没接 `QpComplete` trace，就先接上
4. 计算这条流的 `sip/dip`
5. 为这条流分配一对新的 `sport/dport`
6. 构造 `RdmaClientHelper`
7. 只把应用安装在源节点
8. 在 `startTimeNs` 时刻启动应用

要特别注意：

- 这里没有安装一个独立的 “RdmaServer 应用”
- 目的端真正负责收包和回 ACK/NACK 的，是它本机的 `RdmaHw`

### 11.18.6 `RdmaClient` 启动后第一步做了什么

`RdmaClient::StartApplication()` 的逻辑非常短：

- 拿到本机 `RdmaDriver`
- 调 `rdma->AddQueuePair(...)`

它没有：

- 创建 `Socket`
- 调 `Connect()`
- 调 `Send()`

也就是说，`RdmaClient` 在这里更像是“流描述对象”，它的职责是把一条流交给 RDMA 栈，而不是自己发包。

### 11.18.7 `RdmaDriver` 和 `RdmaHw` 如何创建 QP

`RdmaDriver::AddQueuePair()` 只是把参数原样转发给 `RdmaHw::AddQueuePair()`。

真正创建 QP 的地方是 `RdmaHw::AddQueuePair()`。它会：

1. `CreateObject<RdmaQueuePair>(pg, sip, dip, sport, dport)`
2. 设置：
   - `size`
   - `win`
   - `baseRtt`
   - `stopTime`
   - 应用完成回调 `notifyAppFinish`
3. 用 `GetNicIdxOfQp()` 决定这条 QP 挂到哪个 NIC
4. 把 QP 加入该 NIC 的 `qpGrp`
5. 用 `(dip, sport, pg)` 作为 key 填到 `m_qpMap`
6. 按当前拥塞控制模式初始化速率状态
7. 调 `m_nic[nic_idx].dev->NewQp(qp)`

这里最关键的两个状态是：

- `snd_nxt`：下一个待发送字节序号
- `snd_una`：尚未被累计确认的最小字节序号

后续 RDMA 的窗口控制、重传和完成判断，都是围绕这两个指针展开的。

### 11.18.8 NIC 如何被唤醒并发送首包

`QbbNetDevice::NewQp()` 做的事情也很直接：

- 把 `qp->m_nextAvail` 设成当前时刻
- 立刻调用 `DequeueAndTransmit()`

之后就进入 NIC 主导的发送模型，而不是应用主导的发送模型。

在 `QbbNetDevice::DequeueAndTransmit()` 里，如果这块网卡有 RDMA 栈：

1. 调 `m_rdmaEQ->GetNextQindex(m_paused)` 选下一个可发对象
2. 如果高优先级 ACK 队列里有包，优先发 ACK/NACK
3. 否则在所有 QP 间轮询

`RdmaEgressQueue::GetNextQindex()` 选普通 QP 时，会检查：

- 这条 QP 对应的 `pg` 是否被 `PFC` 暂停
- `GetBytesLeft() > 0`
- `!qp->IsWinBound()`
- `qp->m_nextAvail <= Now`

也就是说，一条 QP 就算存在，也不是随时都能发；它必须同时满足：

- 还有数据没发完
- 当前未超窗口
- 没被 pause
- 速率控制允许当前时刻发包

### 11.18.9 `RdmaHw::GetNxtPacket()` 如何真正组包

当 `RdmaEgressQueue` 选中一条 QP 后，会调用：

- `m_rdmaGetNxtPkt(qp)`

也就是 `RdmaHw::GetNxtPacket(qp)`。

它做的事情是：

1. 先决定这次 payload 大小
   - `payload_size = min(GetBytesLeft(), m_mtu)`
2. 创建 payload packet
3. 加 `RdmaHeader`
   - `seq = qp->snd_nxt`
   - `pg = qp->m_pg`
4. 加 `UdpHeader`
   - `sport = qp->sport`
   - `dport = qp->dport`
5. 加 `Ipv4Header`
   - `source = qp->sip`
   - `destination = qp->dip`
   - `protocol = 0x11`
6. 加 `PppHeader`
7. 更新发送状态
   - `qp->snd_nxt += payload_size`
   - `qp->m_ipid++`

于是线上看到的 RDMA 数据包格式就是：

```text
PPP | IPv4(proto=0x11) | UDP | RdmaHeader | payload
```

紧接着 `QbbNetDevice::DequeueAndTransmit()` 会：

- 调 `TransmitStart(p)` 真正把包打到链路上
- 再通过 `m_rdmaPktSent(lastQp, p, m_tInterframeGap)` 回调到 `RdmaHw::PktSent()`

`PktSent()` 会更新：

- `lastPktSize`
- `rates`
- `m_nextAvail`

所以后续什么时候还能继续发，也是由这里维护的。

### 11.18.10 在 leaf-spine 拓扑里，这个包会走哪条物理路径

从拓扑结构可以直接推出：

- 如果源和目的 server 挂在同一个 leaf 下
  - 路径是 `server -> leaf -> server`
- 如果它们挂在不同的 leaf 下
  - 路径是 `source server -> source leaf -> 某个 spine -> destination leaf -> destination server`

由于 helper 初始化阶段开启了：

- `Ipv4GlobalRouting::RandomEcmpRouting = true`

所以跨 leaf 流量如果存在多条等价 spine 路径，会按 IPv4 全局路由做 ECMP 选择。

RDMA 自己并不在交换机里做单独路由决策；交换机里的转发仍然是标准 IPv4 路由决定出端口。

### 11.18.11 包进入交换机后，和普通包一样先进入节点协议栈

leaf 或 spine 收到包时，执行的是 `QbbNetDevice::Receive()`。

对交换机节点来说，`HasRdmaStack()` 为假，所以会走“switch”分支：

1. 给包打上 `InterfaceTag`
2. 调 `ProcessHeader(packet, prot)` 处理链路层头
3. 调 `m_rxCallback(this, packet, prot, GetRemote())`

这里要抓住一个原则：

- 交换机不会把 RDMA 数据包交给 `RdmaHw`
- 交换机只把它当成普通 IPv4 / UDP 或 ACK/NACK 控制包来转发

也就是说，RDMA 的“端系统语义”只存在于 server 上，不存在于 leaf / spine 上。

### 11.18.12 交换机的 egress 路径：`TrafficControlLayer -> QueueDisc -> TrafficManager`

当交换机为这个包选定出端口之后，egress 路径会进入 `TrafficControlLayer::Send()`。

这个函数会：

1. 找到出设备对应的 root qdisc
2. 调 `qDisc->GetEnqueueClasses(item)` 获取分类结果
3. 从分类结果里提取 `traffic class`
4. 把
   - `tmDstPort`
   - `tmTrafficClass`
   写回包对象
5. 调 `tm->CheckAdmission(item)`

`SetupRouterPacketFilterDefault()` 事先在每个 leaf / spine 的每个输出 root qdisc 上都装了规则：

- 所有 UDP (`0x11`) -> class `2`
- RDMA ACK (`0xFC`) -> class `2`
- RDMA NACK (`0xFD`) -> class `2`

所以默认实现下：

- RDMA 数据包进交换机以后会被当作 UDP，分到 `traffic class 2`
- RDMA ACK/NACK 也会被分到 `traffic class 2`

这一步和 RDMA 头里的 `pg` 无关。换句话说：

- `pg` 是主机 RDMA 栈内部的队列组编号
- `tmTrafficClass` 是交换机 queue disc / traffic manager 使用的分类结果

### 11.18.13 `TrafficManager` 在交换机里怎么接住这个包

`TrafficManager::CheckAdmission()` 会先调用 admission control，再进入
`PacketAdmissionChecked()`。

这里它会读取包上已经写好的：

- `port = item->GetPacket()->GetTmDstPort()`
- `tc = item->GetPacket()->GetTmTrafficClass()`

然后：

1. 用 `(port, tc)` 映射到一个 VOQ id
2. 根据 admission 结果把包放入 SRAM 或 DRAM
3. 调 `m_voqManager->Enqueue(item, voqId)`

所以对 RDMA 包来说，交换机内部并没有“特殊的 RDMA 缓冲区”：

- 它仍然进入 `VOQ = output port x traffic class`
- 仍然走这套 hybrid-buffer 的 SRAM/DRAM admission 和调度逻辑

包后续从 VOQ 被读出后，`TrafficManager` 会调用对应端口的 `OutputQueueManager::Run()`，
再驱动该端口的 output qdisc 继续发送。

### 11.18.14 目的 server 如何把 RDMA 包从普通协议栈旁路出去

当包最终到达目的 server 时，仍然先进入 `QbbNetDevice::Receive()`。

但这次 `HasRdmaStack()` 为真，所以逻辑和交换机不同：

1. 先复制一个包副本
2. 去掉 `PPP`
3. 去掉 `Ipv4`
4. 只看 IPv4 protocol

然后分两种情况：

- 如果 `protocol == 0x06`
  - 说明是 TCP，交回普通协议栈
- 否则
  - 直接调用 `m_rdmaReceiveCb(packet, ch)`
  - 也就是 `RdmaHw::Receive(packet, ch)`

这就是这条分支里 RDMA 和默认 UDP/TCP 最大的结构性区别：

- 默认 UDP/TCP 进 host 后继续走 socket 协议栈
- RDMA 进 host 后在 `NetDevice` 层就被旁路到 `RdmaHw`

### 11.18.15 `RdmaHw::Receive()` 如何区分数据包和控制包

`RdmaHw::Receive()` 完全按 IPv4 protocol 分派：

- `0x11` -> `ReceiveUdp()`
- `0xFC` -> `ReceiveAck()`
- `0xFD` -> `ReceiveAck()`
- `0xFF` -> `ReceiveCnp()`

所以：

- 数据包和 ACK/NACK 不是走同一套头格式
- 但它们最后都汇聚到 `RdmaHw`

### 11.18.16 目的端收到数据包后，如何判断该回 ACK 还是 NACK

真正处理 RDMA 数据包的是 `RdmaHw::ReceiveUdp()`。

它会先做几件事：

1. 读取 IPv4 ECN bits
2. 根据包大小减去头长，算出 payload 大小
3. 按流标识找到或创建一个 `RdmaRxQueuePair`

这里接收侧状态机维护的核心变量是：

- `ReceiverNextExpectedSeq`

接着它调用：

- `ReceiverCheckSeq(ch.udp.seq, rxQp, payload_size)`

这个函数的逻辑可以概括成三种情况：

1. `seq == expected`
   - 按序包
   - 推进 `ReceiverNextExpectedSeq`
   - 如果到达 ACK 间隔或 chunk 边界，就回 `ACK`

2. `seq > expected`
   - 中间有洞
   - 需要回 `NACK`
   - `NACK` 里带的还是当前期望的 `expected`

3. `seq < expected`
   - 重复包
   - 不推进接收状态

所以这个实现的 ACK/NACK 语义是非常直接的：

- `ACK(seq)`：累计确认到 `seq`
- `NACK(seq)`：我现在还在等 `seq`

### 11.18.17 目的端如何生成 ACK/NACK

如果 `ReceiveUdp()` 判定需要回 ACK 或 NACK，就会构造一个 `qbbHeader`：

- `seq = rxQp->ReceiverNextExpectedSeq`
- `pg = ch.udp.pg`
- `sport = ch.udp.dport`
- `dport = ch.udp.sport`
- `IntHeader = ch.udp.ih`

如果入向数据包带有 ECN 标记，还会：

- `seqh.SetCnp()`

之后它再包上：

- `Ipv4Header(protocol = 0xFC 或 0xFD)`
- `PppHeader`

也就是：

```text
PPP | IPv4(proto=0xFC/0xFD) | qbbHeader
```

最后它不会把 ACK/NACK 放到普通队列，而是：

- `RdmaEnqueueHighPrioQ(newp)`
- `TriggerTransmit()`

这意味着 ACK/NACK 在 host NIC 上拥有比普通 RDMA 数据包更高的发送优先级。

### 11.18.18 为什么 ACK/NACK 会比普通数据更快被发出去

因为 `RdmaEgressQueue::GetNextQindex()` 的第一条判断就是：

- 如果 ACK 高优先级队列非空，直接返回 `-1`

而 `DequeueQindex(-1)` 会直接从 `m_ackQ` 里取包。

因此在 host NIC 的本地发送调度上，顺序是：

1. 先发 ACK/NACK
2. 再在各个普通 QP 之间轮询发数据

这和 TCP 把 ACK 混在同一套 socket / TCP 发送逻辑里不一样；这里 ACK/NACK 是 NIC 层的显式高优先级控制流量。

### 11.18.19 源端收到 ACK/NACK 后会做什么

源端 server 收到 ACK/NACK 时，也会经过：

- `QbbNetDevice::Receive()`
- `m_rdmaReceiveCb(...)`
- `RdmaHw::Receive()`
- `RdmaHw::ReceiveAck()`

`ReceiveAck()` 先从 `qbbHeader` 里取出：

- `pg`
- `dport`
- `seq`
- `flags`

然后用：

- 对端 IP
- `dport`
- `pg`

查回原来的发送侧 `RdmaQueuePair`。

之后：

1. 如果是正常 ACK
   - 调 `qp->Acknowledge(seq)`
   - 推进 `snd_una`

2. 如果是 NACK
   - 也会先按 `seq` 更新确认点
   - 再调用 `RecoverQueue(qp)`
   - 把 `snd_nxt` 拉回 `snd_una`

3. 如果 `flags` 里带 `CNP`
   - 交给拥塞控制逻辑处理

4. 不同拥塞控制模式再消费 ACK 里的反馈
   - `HPCC` 用 `ack.ih`
   - `TIMELY` 用时间戳算 RTT
   - `DCTCP` 用 `CNP` 位更新 `alpha`
   - `HPCC-PINT` 用 `GetPower()`

最后它会调：

- `dev->TriggerTransmit()`

原因很简单：

- ACK 可能推进了窗口
- NACK 可能触发了重传
- 所以源端 NIC 现在可能又有新包可以发了

### 11.18.20 一条流什么时候算完成

当 `ReceiveAck()` 推进完状态后，如果：

- `qp->IsFinished() == true`

就会调用：

- `QpComplete(qp)`

`RdmaHw::QpComplete()` 会：

1. 取消相关拥塞控制定时器
2. 调 `m_qpCompleteCallback(qp)`
   - 这会走到 `RdmaDriver::QpComplete()`
   - 再触发 helper 之前接上的 `QpComplete` trace
3. 调 `qp->m_notifyAppFinish()`
   - 对应 `RdmaClient::Finish()`
4. 调 `DeleteQueuePair(qp)` 把它从 `m_qpMap` 删除

而 helper 侧的 `TraceRdmaFlowCompletion()` 会把这一行写进：

- `rdma-fct-<simName>.csv`

格式是：

- `completion_time_ns,start_time_ns,src_ip,dst_ip,src_port,dst_port,pg,size_bytes,fct_ns`

### 11.18.21 把整条路径再压缩成一句话

这个分支里一条 RDMA 流的完整路径其实是：

- CSV 定义流
- helper 在源端安装 `RdmaClient`
- `RdmaClient` 把流交给 `RdmaDriver/RdmaHw`
- `RdmaHw` 创建 QP，并把它挂到 server 的 `QbbNetDevice`
- NIC 主动从 QP 拉包，组装成 `UDP + RdmaHeader`
- 包在 leaf/spine 上按普通 IPv4 包转发，但 egress 仍然进入 `TrafficManager`
- 目的端 `QbbNetDevice` 把非 TCP 包旁路给 `RdmaHw`
- `RdmaHw` 用 `seq` 检查顺序并回 ACK/NACK
- ACK/NACK 以高优先级控制包返回源端
- 源端 `RdmaHw` 更新窗口、重传状态和拥塞控制
- 全部字节确认后触发 `QpComplete`，helper 写出 FCT 结果

## 11.19 当前 leaf-spine 拓扑里的交换机是如何选择路由的

当前 leaf-spine 拓扑里的 leaf 和 spine 交换机，本质上都被当成安装了 ns-3 `InternetStack`
的三层 IP 节点来处理。它们没有单独实现一套路由协议，也没有写一个 leaf-spine 专用的
“交换机转发表算法”。

实际使用的路由机制是：

- `Ipv4GlobalRouting`

### 11.19.1 路由表是怎么装进去的

在 `LeafSpineSimHelper::CreateTopology()` 里，helper 会：

- 创建 `Ipv4GlobalRoutingHelper`
- 创建 `Ipv4ListRoutingHelper`
- 把 `globalRouting` 以优先级 `0` 加进去
- 用这个 routing helper 给 `spine`、`leaf`、`server` 全部安装 `InternetStack`

建完链路并分配完 IP 地址之后，它会调用：

- `Ipv4GlobalRoutingHelper::PopulateRoutingTables()`

所以当前实现下：

- 路由表是启动时一次性由 ns-3 全局路由模块自动计算的
- 不是运行时动态学习
- 也不是由 `TrafficManager` 或 RDMA 栈参与计算

### 11.19.2 交换机查路由时到底看什么字段

`Ipv4GlobalRouting::LookupGlobal()` 的输入只有：

- 目标 IP 地址 `dest`
- 可选的输出接口约束 `oif`

它会在本节点上收集所有匹配这个目标地址的：

- host route
- network route
- external route

然后从中选一条。

这意味着当前交换机的选路依据是：

- 目标 IP 地址

而不是：

- TCP/UDP 端口
- RDMA 的 `pg`
- 五元组 hash
- flowlet
- packet size
- traffic class

所以对交换机来说，RDMA 包和普通 UDP/TCP 包在“选哪条 L3 路由”这件事上没有本质区别；
真正影响它选路的还是目的 IP。

### 11.19.3 有多条等价路径时怎么选

helper 默认在 `SimHelper::ConfigRoute()` 里设置了：

- `ns3::Ipv4GlobalRouting::RandomEcmpRouting = true`

而 `Ipv4GlobalRouting::LookupGlobal()` 的逻辑是：

- 如果找到多条可达目的地址的匹配路由
- 并且 `RandomEcmpRouting = true`
- 就在这些候选路由里均匀随机选一条

代码里是直接：

- `selectIndex = m_rand->GetInteger(0, allRoutes.size() - 1)`

所以当前 leaf-spine 里的 ECMP 行为是：

- 有多条等价下一跳时，随机选一路

不是：

- 固定永远选第一条
- 按五元组做一致性 hash
- 按流保持 sticky route

### 11.19.4 这是按流选路，还是按包选路

从 `Ipv4GlobalRouting` 的调用路径看：

- 发包时 `RouteOutput()` 会调用一次 `LookupGlobal()`
- 转发时 `RouteInput()` 也会调用一次 `LookupGlobal()`

因此当前这套实现更准确地说是：

- 每次做 IPv4 路由查找时随机从 ECMP 候选里选一条

也就是说，它更接近“按查表随机”，而不是一个显式的“按流固定 ECMP”。

在这个分支里没有看到额外的：

- per-flow ECMP cache
- 五元组一致性 hash
- flowlet-aware rerouting

所以如果同一条流的多个包分别触发独立查表，它们理论上可以被分配到不同的等价路径上。

### 11.19.5 放到 leaf-spine 拓扑里具体会怎么走

对于一条跨 rack 流量，当前拓扑上的路由选择可以概括成：

1. 源 server 到本 rack leaf
   - 唯一路径

2. 源 leaf 到目标 rack
   - 如果有多个 spine 都能到达目标 leaf
   - `Ipv4GlobalRouting` 会在这些等价下一跳里随机选一个 spine

3. 选中的 spine 到目标 leaf
   - 对当前这种 full-mesh leaf-spine 结构，通常是唯一直接下一跳

4. 目标 leaf 到目标 server
   - 唯一路径

所以真正存在 ECMP 选择空间的，主要是：

- `leaf -> spine`

而不是：

- `spine -> leaf`
- `leaf -> server`

### 11.19.6 路由选择和 `TrafficManager` 的关系

当前交换机里的顺序是：

1. 先由 IPv4 路由决定“出哪个口”
2. 再进入 `TrafficControlLayer::Send()`
3. root qdisc 根据协议等规则给包分 `traffic class`
4. `TrafficManager` 把包放进对应 `VOQ = output port x traffic class`

所以：

- 路由先决定 `port`
- queue disc / packet filter 再决定 `traffic class`
- `TrafficManager` 只做 admission / buffering / dequeue

它不负责算下一跳，也不参与 ECMP 选择。

### 11.19.7 RDMA 主机侧的 `PopulateRdmaRoutingTables()` 和交换机路由不是一回事

这个分支里还有一个容易混淆的地方：server 侧也有一张 `RdmaHw::m_rtTable`。

但那张表的作用只是：

- 对某个目的 server IP，决定本机该用哪个 `QbbNetDevice` 发出这条 RDMA 流

它不决定 fabric 里的路径，不决定 leaf 选哪个 spine，也不替代交换机的 IPv4 路由表。

一句话区分：

- `PopulateRdmaRoutingTables()`：主机侧选本机 NIC
- `Ipv4GlobalRoutingHelper::PopulateRoutingTables()`：网络侧给 server / leaf / spine 安装 L3 路由

### 11.19.8 一句话总结

当前 leaf-spine 交换机的路由选择方式是：

- 用 ns-3 的 `Ipv4GlobalRouting`
- 按目标 IP 查表
- 多条等价路径时用 `RandomEcmpRouting` 做均匀随机 ECMP
- 没有额外的 per-flow hash、flowlet 或自定义交换机路由算法

## 11.20 当前 RDMA 流量的 FCT 是如何计算的

这个分支里的 RDMA FCT 不是从接收端应用层统计出来的，也不是用
`FlowMonitor timeLastRxPacket - timeFirstTxPacket` 这类通用公式算的。

它的定义更直接：

- 起点：源端这条 RDMA 流对应的 `RdmaQueuePair` 被创建的时刻
- 终点：源端处理到“这条流已经完成”的时刻
- FCT：`completion_time_ns - start_time_ns`

真正写文件的是：

- `LeafSpineSimHelper::TraceRdmaFlowCompletion(Ptr<RdmaQueuePair> qp)`

它直接做的事情是：

- `completionNs = Simulator::Now().GetNanoSeconds()`
- `startNs = qp->startTime.GetNanoSeconds()`
- `fctNs = completionNs - startNs`

然后把结果写到：

- `rdma-fct-<simName>.csv`

### 11.20.1 FCT 的起点是怎么确定的

`CreateRdmaTraffic()` 会根据 CSV 里的 `start_time_ns` 安排源端应用启动：

- `sourceApp.Start(NanoSeconds(flow.startTimeNs))`

当这个事件触发时，`RdmaClient::StartApplication()` 会直接调用：

- `RdmaDriver::AddQueuePair(...)`

再往下，`RdmaHw::AddQueuePair()` 会创建：

- `CreateObject<RdmaQueuePair>(pg, sip, dip, sport, dport)`

而 `RdmaQueuePair` 构造函数里第一件事就是：

- `startTime = Simulator::Now()`

所以当前实现下，FCT 的起点本质上是：

- QP 创建时间

它通常和 CSV 里的 `start_time_ns` 一致，因为 QP 正是在 `RdmaClient` 的启动时刻创建的。

但这里要注意一个细节：

- 它不是“第一个 RDMA 数据包真正从 NIC 发出去的时刻”

因此当前 FCT 会包含：

- 从应用启动到 QP 创建这一步的时间
- QP 创建后到首包真正被 NIC 发出的等待时间

不过在当前实现里，`QbbNetDevice::NewQp()` 会立刻触发一次 `DequeueAndTransmit()`，所以通常这段额外偏移不会很大。

### 11.20.2 FCT 的终点是怎么确定的

终点不是目的端“最后一个数据包到达”的时间，而是：

- 源端收到最终累计确认并认定这条流已经完成的时间

具体过程是：

1. 目的端 `RdmaHw::ReceiveUdp()` 收到数据包后，根据 `seq` 和接收状态更新
   `ReceiverNextExpectedSeq`
2. 然后回一个 ACK 或 NACK
3. 这个 ACK/NACK 里携带的 `qbbHeader.seq` 表示：
   - 接收端当前期望的下一个字节序号
4. 源端 `RdmaHw::ReceiveAck()` 收到控制包后，执行：
   - `qp->Acknowledge(seq)`
5. `Acknowledge()` 会把：
   - `snd_una = ack`
6. 接着 `ReceiveAck()` 立刻检查：
   - `qp->IsFinished()`

而 `RdmaQueuePair::IsFinished()` 的正常完成判定条件是：

- `snd_una >= m_size`

也就是说，正常情况下，一条流完成的定义是：

- 源端已经收到了累计确认，确认点覆盖了这条流的全部字节

一旦条件满足，源端会调用：

- `RdmaHw::QpComplete(qp)`

然后依次走到：

- `RdmaDriver::QpComplete(qp)`
- `LeafSpineSimHelper::TraceRdmaFlowCompletion(qp)`

所以写进 FCT 文件里的 `completion_time_ns`，本质上是：

- 源端处理到最终完成条件时的 `Simulator::Now()`

不是：

- 最后一个数据包到达目的端的时间
- 目的端应用层“收完了”的时间
- 交换机里最后一次出队时间

### 11.20.3 当前 FCT 其实是“sender-side completion”

把上面的起点和终点合起来，当前 RDMA FCT 更准确的说法是：

- sender-side flow completion time

因为它两端都站在源端视角：

- 起点来自源端创建 QP 的时刻
- 终点来自源端收到最终确认并判定完成的时刻

所以它天然包含：

- 数据从源端走到目的端的正向传输时间
- 目的端生成 ACK/NACK 的处理时间
- ACK/NACK 从目的端返回源端的反向传输时间
- 源端处理最终 ACK 的时间

### 11.20.4 `rdma-fct-*.csv` 里每一列是什么意思

当前 helper 输出的表头是：

- `completion_time_ns,start_time_ns,src_ip,dst_ip,src_port,dst_port,pg,size_bytes,fct_ns`

它们分别表示：

- `completion_time_ns`：源端判定这条流完成时的仿真时间
- `start_time_ns`：这条流对应 QP 的创建时间
- `src_ip`：源 IP
- `dst_ip`：目的 IP
- `src_port`：源端 RDMA/UDP 端口
- `dst_port`：目的端 RDMA/UDP 端口
- `pg`：这条流的 RDMA `Priority Group`
- `size_bytes`：这条流的总字节数，也就是 `qp->m_size`
- `fct_ns`：`completion_time_ns - start_time_ns`

所以这份文件并不只是“一个 FCT 数字”，它还把：

- 哪条流
- 多大
- 用了哪个 `pg`
- 从什么时候开始

一起记录下来了。

### 11.20.5 `stopTime` 对 FCT 的影响

这里还有一个需要特别注意的边界条件。

`RdmaQueuePair::IsFinished()` 不是只看：

- `snd_una >= m_size`

它还额外看：

- `Simulator::Now() > stopTime`

也就是说，从代码定义上讲，一条 QP 在两种情况下都会被认为“完成”：

- 所有字节都已经被累计确认
- 当前时间已经超过这条 QP 的 `stopTime`

在当前 leaf-spine helper 里，默认设置是：

- `m_rdmaDefaultStopTime = m_stopTime`

也就是默认把 QP 的 `stopTime` 设成整个仿真的停止时间。

所以在默认配置下，通常可以把 `rdma-fct-*.csv` 理解为：

- 基于最终 ACK 的真实完成时间

但如果你后面改了 RDMA 应用或 helper，让某条流的 `stopTime` 早于仿真结束时间，
那么这份 FCT 结果就可能带有“被 stop time 截断”的语义，而不再是纯粹的全字节确认完成时间。

### 11.20.6 用一句话把源码链路串起来

当前 RDMA FCT 的完整源码路径可以压缩成：

- `CreateRdmaTraffic()` 用 `start_time_ns` 启动 `RdmaClient`
- `RdmaClient::StartApplication()` 调 `RdmaDriver::AddQueuePair()`
- `RdmaHw::AddQueuePair()` 创建 `RdmaQueuePair`，并在构造函数里记下 `startTime`
- 流传输过程中，目的端不断回 ACK/NACK
- 源端 `ReceiveAck()` 用 ACK 推进 `snd_una`
- 当 `snd_una >= m_size` 时，`IsFinished()` 返回 true
- `QpComplete()` 触发 helper 的 `TraceRdmaFlowCompletion()`
- helper 用 `Simulator::Now() - qp->startTime` 写出最终 `fct_ns`
