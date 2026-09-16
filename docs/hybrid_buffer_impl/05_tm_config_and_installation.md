# 05. `TrafficManagerConfig` 与安装流程

本章按当前 `TrafficManagerConfig`、`TrafficManagerHelper` 的实现说明配置如何进入
运行时对象图。配置对象只保存参数；factory 在 `Setup()` 中准备，真正的对象创建和连接在
`Install(node)` 中完成。

## 1. 主要源码文件

- `src/traffic-control/model/traffic-manager-config.h`
- `src/traffic-control/model/traffic-manager-config.cc`
- `src/traffic-control/helper/traffic-manager-helper.h`
- `src/traffic-control/helper/traffic-manager-helper.cc`
- `src/traffic-control/model/traffic-manager.h`
- `src/traffic-control/model/traffic-manager.cc`

## 2. `TrafficManagerConfig`：配置面

### 2.1 拓扑规模

- `nPort`
- `nTrafficClass`

helper 用 `nPort * nTrafficClass` 创建 `VirtualOutputQueueManager` 的 VOQ。VOQ 的
端口和 traffic class 由 `TrafficManager::MapVOQId(port, tc)`、`MapVOQPort()` 和
`MapVOQTC()` 互相映射。

### 2.2 存储和端口资源

配置字段以及它们的实际去向如下：

| 配置字段 | 安装时使用位置 |
| --- | --- |
| `sramBufferSize`, `sramBufferNum` | `OnChipBuffer` factory |
| `dramBufferSize`, `dramBufferNum` | `OffChipBuffer` factory |
| `dramAtomicOpsize`, `dramConfigPath`, `dramChannelNum`, `dramClockPeriod` | `MemorySystem` factory |
| `wcacheChunckSize`, `wcacheChunckNum` | `OffChipBuffer` factory；chunk 数还用于 DRAM batch 设置 |
| `egressBufferSize` | 所有端口的默认 egress 配置 |
| `egressBufferSizePerPort` | 非空时按端口覆盖默认 egress 配置 |

`TrafficManagerConfig::GetEgressBufferSize(port)` 返回“配置的 egress 容量加一个
`dramBufferSize` credit”，而不是原始的 `egressBufferSize`。安装时这个有效容量同时
用于端口 root `QueueDisc`、它的 child `QueueDisc` 和 `OutputQueueManager`。`CreditSize`
则在 `Setup()` 中固定为 `dramBufferSize`。

`CheckValid()` 会检查全局 egress 容量为正，per-port 向量为空或长度恰好为 `nPort`，
且每个 per-port 容量为正；还会检查加 credit 不溢出，以及
`dramChannelNum * wcacheChunckSize == dramBufferSize`。

### 2.3 buffer model、策略和调度字段

当前枚举和值是：

- `BufferModel`
  - `SRAM_ONLY`
  - `SRAM_EVICT_DRAM`
  - `DRAM_DIRECT`
- `BufferManagerPolicy`
  - `DT`
  - `BANDWIDTH_AWARE`（打印为 `BBM`）
  - `OCCAMY`
  - `PUSHOUT`
  - `THEMIS`
  - `NONE`（没有对应 factory 分支，不能用于安装）
- `AdmissionPolicy`
  - `SRAM_ONLY`
  - `HYBRID`
- `DramTriggerMode`
  - `REACTIVE`
  - `PROACTIVE`
- `WcachePolicy`
  - `BANDWIDTH_AWARE`
  - `FIFO`
- `ThemisVariant`
  - `LEGACY`
  - `PORTWISE`
- `ScheduleHierarchy`
  - `DEFAULT`
  - `TC8`

此外还有：

- `enablePerVoqBandwidthWeight`：是否根据每个 VOQ 的周期到达/出队字节更新 `step`。
- `themisPortwiseSwapOutAlpha`、`themisPortwiseSwapInAlpha`：Themis portwise 门限。
- `m_protectedMap`：`(port, tc)` 列表。安装时对应 VOQ 的 `sramOnly` 标志会被设为 true，
  使该队列不能放入 DRAM。

`schedulerHierarchy` 当前由配置对象保存并打印，但 `TrafficManagerHelper::Install()`
不会据此选择另一棵调度树；helper 仍固定创建本章第 5 节所述的 credit/eviction 树。

配置组合还受 `CheckValid()` 约束：Themis 必须使用 `DRAM_DIRECT + HYBRID`；
`SRAM_ONLY` 或 `SRAM_EVICT_DRAM` 必须使用 `AdmissionPolicy::SRAM_ONLY`；portwise
Themis 要求 swap-out alpha 大于 swap-in alpha。字符串解析函数另外要求两个 alpha 都为
正数；如果代码直接手动填写字段，`CheckValid()` 当前只检查两者的大小关系。

### 2.4 变体解析的实际名称

`TrafficManagerConfig` 提供三个解析函数。它们把字符串转换成一组字段，而不是只设置
`bmPolicy`：

| 函数 | 接受的名称 | 主要结果 |
| --- | --- | --- |
| `ConfigureDtVariant()` | `dt`、`dt-evict`（`dt` 的别名）、`dt-spill`、`dt-bandwidth-aware`、`dt-proactive` | 默认是 `DT + SRAM_EVICT_DRAM + SRAM_ONLY + REACTIVE + FIFO`；`dt-spill` 改为 `DRAM_DIRECT + HYBRID`；`dt-bandwidth-aware` 使用 bandwidth-aware WCache；`dt-proactive` 使用 proactive trigger；后两者均开启 per-VOQ weight |
| `ConfigureBbmVariant()` | `bbm`、`bbm-reactive`、`bbm-pushout`、`bbm-bandwidth-agnostic`、`bbm-no-bandwidth`（后者是别名） | 默认是 `BBM + DRAM_DIRECT + HYBRID + PROACTIVE + BANDWIDTH_AWARE` 并开启 per-VOQ weight；`bbm-reactive` 改为 reactive；`bbm-pushout` 改为 `SRAM_EVICT_DRAM + SRAM_ONLY`；bandwidth-agnostic 改为 FIFO WCache |
| `ConfigureThemisVariant()` | `themis`、`themis-sbm-o<out>-i<in>` | `themis` 使用 legacy；参数化名称使用 portwise，`p` 表示小数点，例如 `o4-i0p125`；两个 alpha 必须为正且 `in < out` |

`dt-sram` 不是 `ConfigureDtVariant()` 接受的名称；使用它的实验入口会单独把
`bufferModel` 设为 `SRAM_ONLY`，再选择 DT 和 SRAM-only admission。`occamy`、`pushout`
也由部分 example 入口直接设置对应枚举，而不是由上述三个解析函数处理。具体实验入口
还可能在解析失败时保留默认配置，因此应以该入口的分支为准。

## 3. `TrafficManagerHelper::Setup()`：只准备 factory

`TrafficManagerHelper` 构造函数保存配置后立即调用 `Setup()`。这一步会打印并执行
`m_tmConfig.CheckValid()`，但不会创建运行时对象。

factory 的实际属性设置是：

1. `TrafficManager`：`PortNum = nPort`、`TrafficClassNum = nTrafficClass`。
2. `OffChipBuffer`：WCache chunk 大小/数量、DRAM buffer 大小/数量。
3. `MemorySystem`：DRAM atomic op size、配置路径、channel 数和 clock period。
4. `TxnQueueInterface`：`TxnQueueNum = dramChannelNum`。
5. `OnChipBuffer`：SRAM buffer 大小/数量。
6. `VirtualOutputQueueManager`：`VOQNum = nPort * nTrafficClass`。
7. `OutputQueueManager`：`CreditSize = dramBufferSize`。

BM policy 还在这一步映射为 admission/eviction 的具体 TypeId：

| `bmPolicy` | admission | eviction |
| --- | --- | --- |
| `DT` | `DTAdmissionControl` | `DTEvictionControl` |
| `BANDWIDTH_AWARE` | `BandwidthAwareAdmissionControl` | `BandwidthAwareEvictionControl` |
| `OCCAMY` | `OccamyAdmissionControl` | `OccamyEvictionControl` |
| `PUSHOUT` | `PushoutAdmissionControl` | `PushoutEvictionControl` |
| `THEMIS` | `ThemisAdmissionControl` | `ThemisEvictionControl` |

`NONE` 或未知值会触发断言；它不是“关闭策略”的运行时选项。

## 4. `Install(node)`：创建并连接对象图

安装首先拒绝已经聚合了 `TrafficManager` 的 node，然后创建 TM 并调用
`tm->SetConfig(m_tmConfig)`。

### 4.1 按 buffer model 创建 off-chip 路径

只有 `UsesOffChipBuffer()` 为 true（即 `bufferModel != SRAM_ONLY`）时，helper 才创建：

- `OffChipBuffer`
- `MemorySystem`
- `DramRequestScheduler`
- `TxnQueueInterface`

随后用 `wcacheChunckSize / dramAtomicOpsize` 设置 DRAM batch size，把 transaction queue
交给 `MemorySystem`，再把 `MemorySystem` 和 `DramRequestScheduler` 交给
`OffChipBuffer`，最后调用 `tm->SetOffChipBuffer()`。SRAM-only 安装不会创建或聚合
off-chip buffer。

`MemorySystem` 与 Ramulator 的接口、请求拆分和 tick 推进机制详见
[第 16 章](16_ramulator_ns3_integration.md)。

### 4.2 创建 on-chip、策略和 VOQ manager

无论 buffer model 如何，helper 都创建并交给 TM：

- `OnChipBuffer`
- 按 `bmPolicy` 选择的 `AdmissionControl`
- 按 `bmPolicy` 选择的 `EvictionControl`
- `VirtualOutputQueueManager`

每个 VOQ 的 concrete type 按以下优先级选择：

1. `bmPolicy == THEMIS`：`ThemisVirtualOutputQueue`。
2. `bufferModel == SRAM_EVICT_DRAM`：`HybridVirtualOutputQueue`。
3. `bufferModel == SRAM_ONLY` 或 `DRAM_DIRECT`：`UnifiedVirtualOutputQueue`。

因此 Themis policy 会优先于 buffer model；它不会使用普通的 Hybrid VOQ 分支。

### 4.3 设置每个 VOQ 的线速门限

helper 按 VOQ 的 `MapVOQPort(i)` 找到出端口，并从该端口 node device 的 `DataRate`
计算一次、再复用于该端口下所有 VOQ：

```text
EvictLowTh  = bytes(rate * 10 us / 8)
EvictHighTh = bytes(rate * 20 us / 8)
```

实际源码常量是 `10'000 ns` 和 `20'000 ns`。计算结果以整数 byte 写入每个 VOQ；高水位
也会存入 VOQ，但当前 DT/BBM 状态切换代码使用的是 `EvictLowTh`，不会读取高水位。
端口越界、没有对应 `NetDevice`、设备没有 `DataRate` 属性、速率为零或计算出的门限
无效时，安装直接终止。

之后遍历 `m_protectedMap`，把 `(port, tc)` 转为 VOQ id，并调用
`SetSramOnlyFlag(true)`。

## 5. 创建调度器

### 5.1 credit scheduler

每个端口创建一个 `LeafNode`，策略为 `SP`，并按 traffic class 顺序挂接该端口的全部
VOQ。每棵树通过 `tm->AddCreditScheduler()` 保存。

### 5.2 普通 eviction scheduler

helper 创建一棵根为 `InternalNode` 的树：

- 根策略：`SP`，子节点为各 traffic class。
- 每个 traffic class 一个 `LeafNode`，策略为 `RR`。
- 每个 leaf 挂接所有端口在该 traffic class 下的 VOQ。

这棵树供普通 `TrafficManager::DoEvict()` 使用。Themis 走自己的 migration 路径；
BBM 以及 DT+bandwidth-aware 在 `SRAM_EVICT_DRAM` 下走 rank-based pushout，都会绕过
这棵普通 eviction scheduler。

## 6. 绑定端口 root `QueueDisc`

安装最后遍历每个端口：

1. 从 node 的 `TrafficControlLayer` 获取该设备的 root `QueueDisc`。
2. 把有效 egress 容量（配置值加一个 DRAM-sized credit）写入 root 和每个 child
   `QueueDisc` 的最大队列大小。
3. 设置 `OutputQueueManager` 的 `Port` 和 `EgressBufferSize`，再创建它。
4. 调用 `oqManager->SetRootQueueDisc(qd)`，然后 `tm->AddOQManager(oqManager)`。

`AddOQManager()` 会把发送 credit callback 和 egress usage trace 接到 TM。最后 TM 聚合
到 node 并返回。因此 hybrid-buffer 没有替换端口 root `QueueDisc`，而是让
`OutputQueueManager` 持有它，并由 `TrafficManager` 通过 OQ manager 驱动 credit 和发送。

## 7. 当前安装关系图

下面的关系图对应当前 factory 和 `Install()` 分支。

```mermaid
flowchart LR
    C[TrafficManagerConfig] --> S[Setup: CheckValid + factories]
    C --> T[TrafficManager::SetConfig]
    C --> E["GetEgressBufferSize(port)<br/>configured size + dramBufferSize credit"]
    S --> I["Install(node)"]
    I --> TM[TrafficManager]
    I --> OCB[OnChipBuffer]
    I --> VQM["VirtualOutputQueueManager<br/>VOQNum = nPort * nTrafficClass"]
    I --> P["Admission/Eviction concrete policy"]
    I --> Q["VOQ concrete type<br/>Themis > bufferModel"]
    I --> SCH["Credit + ordinary eviction trees"]
    I --> OQ["OutputQueueManager per port"]
    I -->|bufferModel != SRAM_ONLY| OCBUF[OffChipBuffer]
    I -->|bufferModel != SRAM_ONLY| MS[MemorySystem]
    I -->|bufferModel != SRAM_ONLY| DS[DramRequestScheduler]
    I -->|bufferModel != SRAM_ONLY| TX[TxnQueueInterface]
    MS -->|SetTxnQueueInterface| TX
    OCBUF -->|SetMemorySystem| MS
    OCBUF -->|SetDramScheduler| DS
    TM --> OCB
    TM --> VQM
    TM --> P
    TM --> OQ
    OQ --> QD[root + child QueueDisc max size]
    E --> OQ
```
