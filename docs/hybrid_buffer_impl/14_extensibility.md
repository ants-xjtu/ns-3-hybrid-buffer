# 14. 扩展点

本章以当前 helper、模型和构建文件的连接方式说明扩展入口。新增组件时要同时维护
配置枚举、factory 分支、CMake 清单和 focused test，避免“类已经写好但安装路径永远
不会创建”的情况。

## 1. 新增一个 buffer management policy

当前 policy 的安装链是：

```text
TrafficManagerConfig::BufferManagerPolicy
    -> TrafficManagerHelper::Setup() 的 admission/eviction factory 分支
    -> Install() 聚合到 TrafficManager
    -> TrafficManager::CheckAdmission()/CheckEviction()
```

建议按以下顺序修改：

1. 在 `traffic-manager-config.h` 的 `BufferManagerPolicy` 增加枚举值，并在
   `traffic-manager-config.cc::ToString()` 增加打印分支。
2. 在 `traffic-manager-helper.cc::Setup()` 增加 admission 和 eviction 的 TypeId
   选择；否则 `Setup()` 会在默认分支断言。
3. 如果策略有 buffer model、admission policy 或 alpha 约束，在
   `TrafficManagerConfig::CheckValid()` 中同步检查。
4. 把新的 `.cc/.h` 加入 `src/traffic-control/CMakeLists.txt` 的 source/header 清单。
5. 在相应 experiment entry 的 `--bm` 分支中调用配置解析函数，或明确设置枚举；不能
   只修改 plotting 脚本中的名称。当前 `dt-sram`、`occamy`、`pushout` 就是由部分
   example 直接设置，而不是由统一的 `Configure*Variant()` 完成。
6. 在 `src/traffic-control/test/` 增加或扩展 focused test，并至少覆盖 factory 类型、
   配置约束和一条 admission/eviction 路径。

Admission policy 的 `DoCheckAdmission()` 应返回完整的 `AdmissionDecision`：成功时返回
`ENQUEUE_SRAM/ENQUEUE_DRAM`，丢弃时返回 `DROP` 和 `SRAM/DRAM/AQM` 之一。Eviction policy
的 `DoCheckEviction()` 返回 true 只表示应该触发已注册的 callback；它不应假设 callback
已经完成了 packet 迁移。

## 2. 新增一种 VOQ 行为

现有 concrete type 是：

- `ThemisVirtualOutputQueue`（`bmPolicy == THEMIS` 优先）
- `HybridVirtualOutputQueue`（`bufferModel == SRAM_EVICT_DRAM`）
- `UnifiedVirtualOutputQueue`（`SRAM_ONLY` 或 `DRAM_DIRECT`）

如果新增 `VirtualOutputQueue` 子类，最小接口仍然是：

- `CheckConfig()`：创建并检查内部 queue。
- `DoEnqueue()`：按 packet location 接收入队 item。
- `DoDequeue()`：遵守 credit，并按当前 bundle/位置生成待发送 items。
- `DoEvict()`：按 chunk 上限生成待迁移 items。

通常还需要实现 `DoDispose()`，释放新增的内部 queue。基类的 `Enqueue()`、`Dequeue()`、
`Evict()` wrapper 负责统一更新 VOQ 统计和 trace；子类应通过这些 public wrapper 工作，
不要绕过它们直接改全局统计。

新类型必须在 `TrafficManagerHelper::Install()` 中加入一个明确的选择分支，并把 source、
header 加入 CMake。`VirtualOutputQueueManager::AddInternalQueue()` 会连接
`PacketDrop`、`PacketEnqueue`、`PacketDequeue`、`PacketEvict` trace；因此自定义 queue
必须继续触发基类 wrapper 的这些事件。

如果 queue 支持 SRAM/DRAM 混合驻留，还要保持以下不变量：

- packet 的 `Location` 与 VOQ 的 SRAM/DRAM 计数一致。
- DRAM item 的 bundle id、offset 和 WCache chunk occupancy 可被 scheduler/manager 读取。
- `MoveItemToDram()`、`MoveItemToSram()` 后 primary/secondary queue 与 VOQ 统计同步。
- `sramOnly` VOQ 不被 `DoEvict()` 选中。

## 3. 新增一种 off-chip 或 readback 行为

DRAM 路径的关键 callback 在 `TrafficManager` 注入：

- `SetOffChipBuffer()` 把 `OffChipBuffer` 的 read-complete 接到 `TrafficManager::ReadComplete()`。
- 同一个 setter 把 off-chip eviction 检查接到 `TrafficManager::CheckEviction()`。
- Themis bundle readback 接到 `OnThemisBundleReadComplete()`。
- `SetOnChipBuffer()` 也把 SRAM read-complete 接到 `ReadComplete()`。
- `SetEvictionControl()` 把 eviction policy 的 callback 接到 `DoEvict()`。

因此修改 `OffChipBuffer::Write()`、`Read()` 或 `RequestDone()` 时，需要同时检查：

1. `MemorySystem` / `TxnQueueInterface` 的 transaction 完成是否仍会到达 `RequestDone()`。
2. 普通 read 是否仍调用 `ReadComplete()`，Themis bundle readback 是否仍调用专用 callback。
3. `DramBundle`、WCache slot、DRAM buffer 释放时机是否与 VOQ 的 location 和统计一致。
4. bundle 正在 readback 时，Themis 的 waiting port/block 状态是否能在完成 callback 中解除。

这条 callback 链不能只在 buffer 类内部验证；应结合 `TrafficManager::PacketDequeued()`、
`PacketEvicted()`、`ReadComplete()` 和 Themis readback 路径做一次端到端测试。

## 4. 新增实验或 workload

优先复用 `examples/hybrid-buffer/helper/` 中的：

- `SimHelper` / `StarSimBase`
- `LeafSpineSimHelper`
- `applications/` 中已有的 scenario/helper

推荐步骤是：

1. 在 helper 层定义拓扑、链路和 `TrafficManagerConfig` 的装配。
2. 在 application 层定义 workload 输入或展开逻辑。
3. 在 `examples/hybrid-buffer/*` 增加薄入口，只负责命令行参数解析、调用配置函数和
   启动 simulation。
4. 让 scenario YAML 成为拓扑、HBM/DRAM 和 per-port egress 参数的来源；已有字段不要
   在新 C++ 入口中重复硬编码。

新入口若提供 `--bm`，必须明确处理配置解析函数返回 false 的情况。统一 parser 当前只
接受 `dt` 系列、`bbm` 系列和 `themis` 系列；`dt-sram`、`occamy`、`pushout` 等值要
像现有 example 一样显式设置对应枚举和 model。

## 5. 最容易打破的边界

### 5.1 policy 与 manager

policy 可以读取聚合对象并设置 admission 结果、packet 的 occupancy/rank、VOQ 状态或
`step` 辅助字段；当前 Themis/BBM admission 也会维护 VOQ 的 rank 计数。policy 不应自己
分配 `DramBundle`、操作 `MemorySystem`、调用 buffer read/write 或更新 TM 的全局 buffered
统计。bundle 分配、写入、迁移、drop 收尾和异步 callback 都由 `TrafficManager`、VOQ 和
buffer 协同完成。

### 5.2 VOQ 与 buffer

VOQ 负责队列顺序、驻留统计、内部 queue 和 eviction 前后的 item 组织。它不应直接调用
`MemorySystem`；DRAM 访问由 TM 通过 `OffChipBuffer` 发起。自定义 VOQ 仍必须让 packet
location、bundle metadata 和基类统计保持一致。

### 5.3 helper 与模型

helper 负责 factory、对象聚合、端口 root `QueueDisc` 绑定、调度器连接和 callback wiring。
它不应把新的 buffer management 算法写进 `StarSimHelper` 或 `LeafSpineSimHelper`；算法
应落在 policy、VOQ 或 TM 的对应层。

## 6. 构建和验证清单

提交扩展前至少核对：

- `src/traffic-control/CMakeLists.txt` 已列出所有新 source/header。
- `TrafficManagerConfig::CheckValid()` 接受且拒绝预期的组合。
- helper 能创建新增 policy/VOQ，且不破坏已有 factory 分支。
- admission drop class、packet location、VOQ 统计和 DRAM bundle 记账一致。
- eviction callback 只在资源和状态条件满足时触发。
- 至少运行相关 focused suite，并运行一条真正经过新路径的 scenario。

## 7. 扩展时的推荐阅读顺序

如果要扩展：

- policy：先看 [05](05_tm_config_and_installation.md)、[06](06_traffic_manager.md)、[10](10_admission_and_eviction.md)，再看对应 policy 源码和 focused test。
- VOQ：先看 [05](05_tm_config_and_installation.md)、[07](07_voq_subsystem.md)、[11](11_runtime_paths.md)，再看基类 wrapper 与三个现有子类。
- DRAM 路径：先看 [06](06_traffic_manager.md)、[08](08_buffer_subsystem.md)、[11](11_runtime_paths.md)，再沿 callback 链核对 `OffChipBuffer` 和 `MemorySystem`。
- 实验框架：先看 [02](02_quick_start.md)、[12](12_experiment_framework.md)、[13](13_inputs_outputs_and_validation.md)，再看目标入口和 scenario YAML。
