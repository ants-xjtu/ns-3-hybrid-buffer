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

- `DT-EVICT`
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

仓库根目录执行：

```bash
./ns3 configure --enable-examples --enable-tests
./ns3 build
```

## 8.2 跑最简单示例

```bash
./ns3 run hybrid-buffer-example
```

这个示例使用 `StarSimHelper`，会自动完成拓扑创建、traffic manager 安装和 tracing。

## 8.3 跑一个更接近论文/实验脚本的用例

```bash
./ns3 run "star-sim-test-01 --bm=DT-EVICT"
```

这个用例会：

- 建一个 6 端口星型拓扑
- 配 100Gbps 链路
- 选择 `DT-EVICT` 这组 buffer management 组合
- 产生多条流并打开 tracing

你也可以切换为：

```bash
./ns3 run "star-sim-test-01 --bm=DT-SPILL"
./ns3 run "star-sim-test-01 --bm=OCCAMY"
./ns3 run "star-sim-test-01 --bm=BBM"
```

## 8.4 一键运行并画图

```bash
./run-and-plot.sh -t star-sim-test-01 -b star-sim-test --bm DT-EVICT
```

这个脚本会：

1. 调用 `./ns3 run`
2. 用 `scripts/split-stats.py` 按端口/优先级拆分统计文件
3. 用 `scripts/plot-stats.py` 生成 PNG 图

常见输出包括：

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
- 各类 `*.png`

## 8.5 批量运行

```bash
./run-basic.sh
```

它会批量运行：

- `star-sim-test-01`
- `star-sim-test-02`
- `star-sim-test-03`

并遍历：

- `DT-EVICT`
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
