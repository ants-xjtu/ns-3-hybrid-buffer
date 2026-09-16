# 12. 实验框架

本章解释 `examples/hybrid-buffer/helper/` 和 `applications/` 里的实验装配层，而不是 `TrafficManager` 本身。

## 1. 主要源码文件

- `examples/hybrid-buffer/helper/sim-helper.h`
- `examples/hybrid-buffer/helper/sim-helper.cc`
- `examples/hybrid-buffer/helper/star-sim-base.h`
- `examples/hybrid-buffer/helper/star-sim-helper.cc`
- `examples/hybrid-buffer/helper/leaf-spine-sim-helper.cc`
- `examples/hybrid-buffer/applications/ai-workload-helper.h`

## 2. `SimHelper`：统一生命周期

先看 helper 层的标准生命周期：

```mermaid
flowchart LR
    I["Initialize()<br/>ConfigTopology / ConfigTransport<br/>ConfigRoute / ConfigTraffic"]
    R["Run() 入口"]
    S["Setup()<br/>Simulator / topology / routing<br/>queue disc / switch / memory / traffic / tracing"]
    X["Run() 继续<br/>optional progress → Stop<br/>Simulator::Run"]
    F["Finish()<br/>EnableDropTracing → drop-stats<br/>EnableFlowMonitor → flow-monitor XML"]
    D["Simulator::Destroy()"]
    I --> R --> S --> X --> F --> D
```

这张图强调的是顺序约束：必须先把 topology、queue disc 和 switch 模型装好，后面的 workload、tracing 和 `Run()` 才有意义。读源码时，如果看到某个阶段依赖前面的对象，这张图就是最短索引。

`SimHelper` 是所有实验 helper 的抽象基类。

### 2.1 `Initialize()`

`Initialize()` 负责前置配置：

1. `ConfigTopology()`
2. `ConfigTransport()`
3. `ConfigRoute()`
4. `ConfigTraffic()`

这一步还不创建节点和应用，只是准备默认参数。

### 2.2 `Setup()`

`Setup()` 是真正开始装实验的地方：

1. `SetupSimulator()`
2. `CreateTopology()`
3. `PopulateRoutingTables()`
4. `SetupHostQueueDisc()`
5. `SetupRouterQueueDisc()`
6. `SetupRouterPacketFilter()`
7. `SetupSwitch()`
8. `AttachMemorySystem()`
9. `CreateTraffic()`
10. `SetupTracing()`

这个顺序很重要，因为它体现了实验层和核心模块的依赖关系：

- 先有节点和设备。
- 再有 queue disc。
- 再有 `TrafficManager`。
- 最后再挂应用和 tracing。

`SetupSimulator()` 选择联合仿真器，`AttachMemorySystem()` 将已安装的内存实例交给它。
单交换机和多交换机如何在事件间推进 Ramulator tick，见
[第 16 章](16_ramulator_ns3_integration.md)。

### 2.3 `Run()`

`Run()` 做的事情很标准：

1. 输出 `"Setup"`。
2. 调用 `Setup()`。
3. 如有需要定期打印进度。
4. `Simulator::Stop(m_stopTime)`。
5. `Simulator::Run()`。
6. `Finish()`。
7. `Simulator::Destroy()`。

### 2.4 `Finish()`

`Finish()` 会：

- 在 `EnableDropTracing` 打开时写 `drop-stats-<SimName>.csv`。
- 在 `EnableFlowMonitor` 打开时生成 `flow-monitor-<SimName>.xml`。

因此，flow monitor 和 drop summary 都是在 helper 基类里统一完成的，不需要每个实验自己
手写。`SimHelper` 默认打开这两个开关；AI workload 入口显式关闭 flow monitor 和
详细 drop tracing，所以它不会产生 flow-monitor XML。

## 3. tracing 与输出目录

`SimHelper::ResolveOutputPath()` 会根据文件名前缀把输出拆进不同子目录，例如：

- `sram/`
- `wbuffer/`
- `hbm/`
- `port/`
- `mmu/`
- `rdma/`
- `flow-monitor/`
- `stats/`
- `drop/`

未匹配的文件名前缀（例如 `tm-stats-*`、`switch-summary-*` 和
`generated-traffic-flows.csv`）直接写在 `OutputDir` 根目录。AI workload 的
`rdma-fct-*` 按前缀写入 `rdma/`；JCT 文件只有在显式指定输出路径时才由 helper 处理。
这解释了为什么很多实验只要设置 `OutputDir`，就能自动得到分门别类的结果树。

## 4. `StarSimBase`

再看实验 helper 和核心模型层之间的分层关系：

```mermaid
flowchart TB
    subgraph U["实验入口与 workload 描述"]
        S["StarSimHelper<br/>拓扑 / 流量 / tracing"]
        L["LeafSpineSimHelper<br/>拓扑 / 流量 / tracing"]
        A["AiWorkloadHelper<br/>scenario/config / application"]
    end
    subgraph M["ns-3 装配层"]
        SB["StarSimBase"]
        MN["MultiNodeBase"]
        H["SimHelper"]
        T["CreateTopology / QueueDisc / SetupSwitch"]
        C["CreateTraffic / SetupTracing"]
    end
    subgraph C0["核心模型复用"]
        TM["TrafficManager"]
        V["VOQ"]
        B["OnChipBuffer / OffChipBuffer"]
        P["Admission / Eviction Policy"]
    end
    S --> SB --> H
    L --> MN --> H
    A --> C
    H --> T
    H --> C
    T --> TM
    C --> TM
    TM --> V --> B
    TM --> P
```

继承关系是 `StarSimHelper -> StarSimBase -> SimHelper`，以及
`LeafSpineSimHelper -> MultiNodeBase -> SimHelper`。前者是单交换机星型骨架，后者
提供多节点 simulator 和全局统计装配。

这张图里 `StarSimHelper` / `LeafSpineSimHelper` 负责拓扑、流量和 tracing 的装配，
`AiWorkloadHelper` 只负责 scenario/config 的解析与 application 安装；中间层负责把这些
选择装配成 ns-3 对象，最底层仍然复用同一套 `TrafficManager`、VOQ 和 buffer 实现。也
就是说，实验层是在“复用模型”，不是重新实现 MMU。

`StarSimBase` 是单交换机星型拓扑实验的骨架类。它负责：

- 保存 router / host 节点和设备。
- 保存 `TrafficManagerConfig`。
- 提供一整套 tracing 开关。

从接口上看，它重点实现：

- `ConfigTopology(...)`
- `CreateTopology()`
- `SetupHostQueueDisc()`
- `SetupRouterQueueDisc()`
- `SetupSwitch()`
- `AttachMemorySystem()`
- `TraceTrafficManager()`
- `TraceOnChipBuffer()`
- `TraceOffChipBuffer()`
- `TracePort()`

`StarSimBase::EnableAllTracing()` 当前打开 DRAM、WCache、SRAM 吞吐量/使用量、VOQ、
TrafficManager、拥塞 VOQ 和 packet arrival tracing；端口吞吐量、packet read latency、
DRAM scheduler 以及 egress port tracing 的调用仍被注释，不能把这个函数理解为打开了
所有 trace source。

### 4.1 `SetupSwitch()`

根据源码搜索，`StarSimBase::SetupSwitch()` 会创建并安装 `TrafficManager`。这一步是实验层和模型层的主连接点。

### 4.2 queue disc 安装

`SetupHostQueueDisc()` 和 `SetupRouterQueueDisc()` 负责给 host 和 router 设备挂 root `QueueDisc`。没有这一步，后面的 `OutputQueueManager` 就拿不到端口 queue disc。

## 5. `StarSimHelper`

`StarSimHelper` 是最常用的单交换机实验入口。

### 5.1 构造时就 `Initialize()`

从 `star-sim-helper.cc` 可以看到，构造函数里直接调用：

- `Initialize()`

因此，默认拓扑、transport 和 traffic 参数会在对象构造时就准备好。

`LeafSpineSimHelper` 构造函数也调用 `Initialize()`；两类 helper 都会在真正的
`Run()`/`Setup()` 之前完成这四项配置。

### 5.2 `SetupRouterPacketFilterDefault()`

这个函数遍历 router 每个端口的 root queue disc，并安装一个 `FiveTuplePacketFilter`，把所有 UDP 流量默认打到 class `7`。

### 5.3 `SetupRouterPacketFilter8COS()`

这一支则按 destination port 做 `dport % 8` 分类，把流量映射到 8 个 class of service。

### 5.4 `CreateTraffic()`

`CreateTraffic()` 遍历 `m_flows`，按 `m_socketType` 创建：

- TCP：`PacketSinkHelper + BulkSendHelper`
- UDP：`PacketSinkHelper + OnOffHelper`

因此，helper 层并不知道“hybrid-buffer 算法”，它只负责把高层流量描述变成应用对象。

## 6. `LeafSpineSimHelper`

虽然本章不逐行展开 `leaf-spine-sim-helper.cc`，但从函数分布可以看出它做了和 `StarSimBase` 同类的工作，只是面向多交换机拓扑：

- `SetupSwitch()`
- `AttachMemorySystem()`
- `CreateTraffic()`
- `SetupRouterPacketFilter*()`
- `SetupHostQueueDisc()`
- `SetupRouterQueueDisc()`
- `TraceTrafficManager()`
- `TraceOnChipBuffer()`
- `TraceOffChipBuffer()`
- `TracePort()`

也就是说，leaf-spine helper 仍然复用同一套核心 `TrafficManager` 实现，只是把装配范围从单交换机扩展到了多交换机。

## 7. `applications/` 的角色

以 `AiWorkloadHelper` 为例，它的职责是：

- `SetScenario(...)`
- `SetConfig(...)`
- `ResolveScenario()`
- `Install(context)`

它把“AI workload 是什么”这个问题，与“交换机如何实现 hybrid-buffer”彻底拆开了。

同理，traffic matrix 相关的 helper 负责：

- 读取矩阵文件。
- 把矩阵展开成多条 UDP flow。

而不会碰 `TrafficManager`、VOQ 或 buffer 代码。

## 8. 小结

实验框架层的核心价值是：

- 用 `SimHelper` 统一生命周期。
- 用 `StarSimBase` / `LeafSpineSimHelper` 封装拓扑与 tracing。
- 用 `applications/` 把 workload 变成 application。

因此，当你要新增一个实验时，优先应该改 helper 或 application 层，而不是直接改 `traffic-manager.cc`。
