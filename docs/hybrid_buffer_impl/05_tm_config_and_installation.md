# 05. `TrafficManagerConfig` 与安装流程

本章结合源码解释：主配置对象定义了什么，`TrafficManagerHelper` 如何把这些配置变成真实对象图。

## 1. 主要源码文件

- `src/traffic-control/model/traffic-manager-config.h`
- `src/traffic-control/helper/traffic-manager-helper.cc`

## 2. `TrafficManagerConfig`：配置面

`TrafficManagerConfig` 是当前主线的统一配置入口。它集中放了三类字段。

### 2.1 拓扑规模

- `nPort`
- `nTrafficClass`

它们决定：

- 一共有多少个端口。
- 每个端口有多少个 traffic class。
- `VirtualOutputQueueManager` 最终会创建多少个 VOQ。

### 2.2 存储资源

- SRAM
  - `sramBufferSize`
  - `sramBufferNum`
- DRAM/HBM
  - `dramBufferSize`
  - `dramBufferNum`
  - `dramAtomicOpsize`
  - `dramChannelNum`
  - `dramConfigPath`
  - `dramClockPeriod`
- WCache
  - `wcacheChunckSize`
  - `wcacheChunckNum`
- egress buffer
  - `egressBufferSize`

这些字段分别流向：

- `OnChipBuffer`
- `OffChipBuffer`
- `MemorySystem`
- `OutputQueueManager`

先看这张图，可以把“配置项到底会流向哪个对象”建立起来：

![图 5-1：配置项到对象的映射](figures/05-config-routing.png)

这张图里蓝色是配置驱动出来的控制对象，绿色是最终消耗这些参数的数据结构或 buffer 组件；后面读 `Setup()` 和 `Install()` 时，可以持续对照这张图看 factory 选择和对象注入。

### 2.3 策略与层次

关键枚举如下：

- `BufferManagerPolicy`
  - `DT`
  - `BANDWIDTH_AWARE`
  - `OCCAMY`
  - `PUSHOUT`
  - `THEMIS`
- `BufferModel`
  - `SRAM_ONLY`
  - `SRAM_EVICT_DRAM`
  - `DRAM_DIRECT`
- `AdmissionPolicy`
  - `SRAM_ONLY`
  - `HYBRID`

此外还有 `m_protectedMap`，用于指定哪些 `(port, tc)` 队列被标记为 `sramOnly`。

## 3. `TrafficManagerHelper::Setup()`：先配 factory

`TrafficManagerHelper` 构造后先调用 `Setup()`，这一步不创建对象，只配置 `ObjectFactory`。

源码里 `Setup()` 主要做了：

1. 校验并打印 `m_tmConfig`。
2. 配 `TrafficManager` factory：
   - `PortNum`
   - `TrafficClassNum`
3. 配 `OffChipBuffer` factory：
   - `WCacheChunckSize`
   - `WCacheChunckNum`
   - `DramBufferSize`
   - `DramBufferNum`
4. 配 `MemorySystem` factory：
   - `DramAtomicOpsize`
   - `DramConfigPath`
   - `DramChannelNum`
   - `ClockPeriod`
5. 配 `OnChipBuffer`、`VirtualOutputQueueManager`、`OutputQueueManager` factory。

其中 `OutputQueueManager` 的 `CreditSize` 默认被设成 `dramBufferSize`，这直接影响后面的 credit 粒度。

## 4. `Setup()`：选策略类型

同一个 `Setup()` 里，`bmPolicy` 会被映射成具体策略类型：

- `DT`
  - `DTAdmissionControl`
  - `DTEvictionControl`
- `BANDWIDTH_AWARE`
  - `BandwidthAwareAdmissionControl`
  - `BandwidthAwareEvictionControl`
- `OCCAMY`
  - `OccamyAdmissionControl`
  - `OccamyEvictionControl`
- `PUSHOUT`
  - `PushoutAdmissionControl`
  - `PushoutEvictionControl`
- `THEMIS`
  - `ThemisAdmissionControl`
  - `ThemisEvictionControl`

因此，实验里的 `--bm` 最终真正影响的是这里的 factory 选择。

## 5. `Install(node)`：创建对象图

`Setup()` 只是把 factory 准备好，真正把对象图拼起来的是 `Install(node)`。下面这张图先给出装配顺序：

![图 5-2：`TrafficManagerHelper::Install()` 装配流程](figures/05-installation-flow.png)

读这张图时可以从左往右看：`TrafficManagerConfig` 先约束 factory 选择，再创建 `TrafficManager`、buffer、policy、VOQ manager、scheduler 和端口侧 `OutputQueueManager`，最后把它们接到 node 已有的 `TrafficControlLayer` / `QueueDisc` 上。

真正的对象创建发生在 `Install(Ptr<Node> node)`。

### 5.1 创建 `TrafficManager`

第一步总是：

- `m_trafficManagerFactory.Create<TrafficManager>()`
- `tm->SetConfig(m_tmConfig)`

### 5.2 按需创建 off-chip 路径

如果 `UsesOffChipBuffer()` 为真，则会创建：

- `OffChipBuffer`
- `MemorySystem`
- `DramRequestScheduler`
- `TxnQueueInterface`

然后 helper 会：

1. 根据 `wcacheChunckSize / dramAtomicOpsize` 设置 DRAM batch size。
2. 把 `TxnQueueInterface` 交给 `MemorySystem`。
3. 把 `MemorySystem` 和 `DramRequestScheduler` 交给 `OffChipBuffer`。
4. 调用 `tm->SetOffChipBuffer(offChipBuffer)`。

### 5.3 创建 on-chip、策略和 VOQ manager

接下来固定创建：

- `OnChipBuffer`
- `AdmissionControl`
- `EvictionControl`
- `VirtualOutputQueueManager`

并分别交给 `TrafficManager`。

### 5.4 为每个 VOQ 选择具体实现

`Install()` 中为每个 VOQ 选择类：

- `bmPolicy == THEMIS`
  - `ThemisVirtualOutputQueue`
- `bufferModel == SRAM_EVICT_DRAM`
  - `HybridVirtualOutputQueue`
- `bufferModel == SRAM_ONLY` 或 `DRAM_DIRECT`
  - `UnifiedVirtualOutputQueue`

这个分派决定了后面 `Dequeue()` 和 `Evict()` 的语义。

### 5.5 配 per-VOQ threshold 和 protected queue

helper 会先用 `MapVOQPort(i)` 找到 VOQ 的出端口，再读取交换机侧 `NetDevice` 的
`DataRate`。同一出端口下的 VOQ 共享由线速时间窗口换算得到的基础阈值：

- `EvictLowTh = egressRate * 10 us / 8`
- `EvictHighTh = egressRate * 80 us / 8`

这里按当前实现中的数值常量描述：高水位窗口是 `80 us`；源码紧邻该常量的行尾注释仍写
着 `20 us`，但实际参与计算的是 `80'000 ns`。换算和缓存按端口执行一次，最终阈值仍以
byte 存入每个 VOQ。端口不存在、设备没有
`DataRate` 属性或速率/阈值无效时，安装会直接失败，避免静默退回与线速不匹配的固定值。

然后把 `m_protectedMap` 中的 `(port, tc)` 映射到 `voqId`，并调用：

- `voq->SetSramOnlyFlag(true)`

## 6. 创建调度器

### 6.1 credit scheduler

每个端口一个 `LeafNode`：

- 策略是 `SP`
- 子节点是该端口下所有 tc 对应的 VOQ

### 6.2 evict scheduler

evict scheduler 是一棵树：

- 根：`InternalNode`
- 根策略：`SP`
- 每个 tc 一个 `LeafNode`
- tc 层策略：`RR`
- 每个 tc 下挂所有端口的同优先级 VOQ

所以驱逐调度是“先看优先级，再在同优先级下轮询多个端口 VOQ”。

## 7. 绑定端口 `QueueDisc`

`Install()` 最后会遍历端口：

1. 从节点的 `TrafficControlLayer` 里取该设备的根 `QueueDisc`。
2. 创建 `OutputQueueManager`。
3. 调用 `oqManager->SetRootQueueDisc(qd)`。
4. `tm->AddOQManager(oqManager)`。

这说明 hybrid-buffer 逻辑不是替换端口 root `QueueDisc`，而是把 `OutputQueueManager` 夹在 `TrafficManager` 和 root `QueueDisc` 之间。
