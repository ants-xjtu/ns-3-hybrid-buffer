# 10. Admission 与 Eviction 策略

本章不把策略写成论文摘要，而是解释：当前代码里策略对象实际决定什么，返回什么，如何被 `TrafficManager` 使用。

## 1. 主要源码文件

- `src/traffic-control/model/admission-control.h`
- `src/traffic-control/model/DT-admission-control.cc`
- `src/traffic-control/model/themis-admission-control.cc`
- `src/traffic-control/model/eviction-control.h`
- `src/traffic-control/model/DT-eviction-control.cc`
- `src/traffic-control/model/themis-eviction-control.cc`

## 2. admission 接口层

`AdmissionControl` 的职责是回答一个问题：

- 这个新包该 `DROP`、`ENQUEUE_SRAM` 还是 `ENQUEUE_DRAM`？

返回值是一个 `AdmissionDecision`，至少包含：

- `result`
- `dropClass`

这意味着 admission 层既给出结果，也给出 drop 的归类：

- `SRAM`
- `DRAM`
- `AQM`
- `NONE`

后续 `TrafficManager::PacketAdmissionChecked()` 会消费这个结构。

接口语义不是单纯的布尔值，而是一个显式三分结果：

```cpp
return {AdmissionCheckResult::DROP, DropClass::AQM};
return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
return {AdmissionCheckResult::ENQUEUE_DRAM, DropClass::NONE};
```

## 3. `DTAdmissionControl`

先把 DT admission 的决策树压缩成一张图：

![图 10-1：`DTAdmissionControl` 决策树](figures/10-admission-decision-tree.png)

这张图最重要的阅读方式是看“状态只参与判断，不在这里被修改”：`STABLE/CONGEST` 只影响新包走 SRAM 还是 DRAM，真正更新 VOQ 状态的是 eviction policy，而不是 admission policy。

### 3.1 依赖对象

`DTAdmissionControl::DoCheckAdmission()` 开头会从聚合对象里取：

- `OnChipBuffer`
- `OffChipBuffer`
- `VirtualOutputQueueManager`
- `TrafficManager`

这说明 DT policy 本身不持有这些对象，而是临时从运行时对象图里拿。

源码开头就是：

```cpp
Ptr<OnChipBuffer> onChipBuffer = GetObject<OnChipBuffer>();
Ptr<OffChipBuffer> offChipBuffer = GetObject<OffChipBuffer>();
Ptr<VirtualOutputQueueManager> voqManager = GetObject<VirtualOutputQueueManager>();
Ptr<TrafficManager> tm = GetObject<TrafficManager>();
```

### 3.2 关键输入

它实际用到的量包括：

- `port` / `tc` / `voqId`
- `dtDropAlpha = tm->GetPriorityDTDropAlpha(tc)`
- `sramOnly = voqManager->GetSramOnlyFlag(voqId)`
- `adminPolicy = tm->GetConfig().admissionPolicy`
- `sramBufferRemain`
- `maxQueueSize`
- WCache / DRAM free 量

### 3.3 决策顺序

从代码顺序看，DT admission 是：

1. 先检查 `maxQueueSize`，超了就 `DROP + AQM`。
2. 如果是 `SRAM_ONLY` 或 VOQ 被 `sramOnly` 保护：
   - 检查 SRAM 余量和 DT alpha 条件。
   - 满足就 `ENQUEUE_SRAM`。
   - 否则 `DROP + SRAM`。
3. 如果允许 hybrid：
   - 若 VOQ 仍是 `STABLE`，优先尝试 `ENQUEUE_SRAM`。
   - 若 VOQ 已 `CONGEST`，尝试 `ENQUEUE_DRAM`。
   - WCache 或 DRAM 不够则 `DROP + DRAM`。

这里最关键的点是：

- DT policy 不自己修改 VOQ 状态。
- 它只是根据 VOQ 当前 `STABLE/CONGEST` 状态，决定要不要把新包直接导入 DRAM。

最能说明这一点的代码片段是：

```cpp
if (adminPolicy == TrafficManagerConfig::AdmissionPolicy::SRAM_ONLY || sramOnly) {
    if ((sramBufferRemain >= sramBufferRequired) &&
        (voqManager->GetNSramBufferOccupy(voqId) + sramBufferRequired <
         dtDropAlpha * sramBufferRemain)) {
        item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
        return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
    }
    return {AdmissionCheckResult::DROP, DropClass::SRAM};
}

if (voqManager->GetState(voqId) == VirtualOutputQueue::State::STABLE) {
    ...
    return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
}

if (!tryEnqueueDram()) {
    return {AdmissionCheckResult::DROP, DropClass::DRAM};
}
return {AdmissionCheckResult::ENQUEUE_DRAM, DropClass::NONE};
```

## 4. `ThemisAdmissionControl`

Themis admission 也返回同样的三类结果，但语义上更偏 rank-aware：

- AQM 条件先行。
- SRAM 可用时优先保留高价值 item。
- DRAM 路径受 open bundle、WCache 和 free dram buffer 约束。

真正复杂的 overflow victim 选择并不全在 `ThemisAdmissionControl` 里，而是在 `TrafficManager::PacketAdmissionChecked()` 的：

- `SelectThemisOverflowVictims(...)`
- `DropThemisBufferedSramItem(...)`

这意味着 Themis 的 admission 逻辑被拆成两层：

- policy 给出初步结果。
- `TrafficManager` 再做更强的 rank-aware 修正。

Themis policy 自身的关键分支是：

```cpp
uint64_t minRank = tm->GetThemisHbmMinRank();
if (rank < minRank) {
    item->GetPacket()->SetSramBufferOccupy(sramBufferRequired);
    return {AdmissionCheckResult::ENQUEUE_SRAM, DropClass::NONE};
}

if (freeWcache < wcacheChunkRequired) {
    return {AdmissionCheckResult::DROP, DropClass::DRAM};
}

if (needNewBundle && freeDramBundle < 1) {
    return {AdmissionCheckResult::DROP, DropClass::DRAM};
}

item->GetPacket()->SetWcacheChunckOccupy(wcacheChunkRequired);
return {AdmissionCheckResult::ENQUEUE_DRAM, DropClass::NONE};
```

## 5. eviction 接口层

`EvictionControl` 的职责不是直接搬包，而是：

- 检查哪些 VOQ 进入 `CONGEST`
- 在适当时机调用 `DoEvict` callback

因此，policy 和真正数据迁移是分开的。

## 6. `DTEvictionControl`

与 admission 相对，DT eviction 更像一个状态机：

![图 10-2：`DTEvictionControl` 状态切换](figures/10-eviction-state-machine.png)

读图时要把橙色条件理解成“进入或退出 `CONGEST` 的边界”，而不是“立刻搬包”。policy 只改 VOQ 状态，后续真正的数据迁移仍然由 `TrafficManager::DoEvict()`、evict scheduler 和 VOQ / buffer 协同完成。

尽管本章不逐行抄源码，但从主线结构可以看出 DT eviction 的作用是：

- 遍历 VOQ。
- 结合：
  - `tm->GetPriorityDTEvictAlpha(tc)`
  - VOQ 当前 SRAM 占用
  - SRAM 剩余资源
  - `evictHighTh/evictLowTh`
- 决定 VOQ 是否从 `STABLE` 进入 `CONGEST`。

当某些 VOQ 被标成 `CONGEST` 后，`TrafficManager::CheckEviction()` 最终会把控制权带回：

- `TrafficManager::DoEvict()`

再由 evict scheduler 去选具体 VOQ，并由 `PacketEvicted(items)` 完成实际迁移。

DT eviction 的核心状态机可以直接从源码看出来：

```cpp
if (state == VirtualOutputQueue::State::STABLE) {
    if ((sramBufferOccupy > congestionAlpha * sramBufferRemain) &&
        (totalByte > evictLowTh)) {
        voqManager->SetState(id, VirtualOutputQueue::State::CONGEST);
    }
} else if (state == VirtualOutputQueue::State::CONGEST) {
    if (totalByte <= evictLowTh) {
        voqManager->SetState(id, VirtualOutputQueue::State::STABLE);
    }
}
```

因此，DT eviction policy 维护的是 VOQ 的拥塞状态边界，而不是直接搬数据。

## 7. `ThemisEvictionControl`

Themis eviction 的特殊之处在于：

- 它不主要依赖普通 VOQ `Evict()`。
- 它更多是配合 `TrafficManager` 中的：
  - `ShouldStartThemisSwapOut()`
  - `ShouldStartThemisSwapIn()`
  - SRAM/HBM rank 索引

因此，在 Themis 路径里，policy 与 `TrafficManager` 的耦合度要明显高于普通 DT 路径。

## 8. 策略对象与 `TrafficManager` 的边界

从当前代码结构看，策略对象只应负责：

- 判断是否接收一个包。
- 判断某个 VOQ 是否应进入拥塞状态。

它们不负责：

- 分配 SRAM。
- 分配 `DramBundle`。
- 更新 packet `Location`。
- 更新全局 buffered 统计。
- 发起真实 DRAM 读写。

这些都属于 `TrafficManager`、VOQ 和 buffer 模块的职责。

## 9. 小结

当前主线中的策略对象可以概括为：

- admission
  - 给出 `DROP / ENQUEUE_SRAM / ENQUEUE_DRAM`
- eviction
  - 给出“哪些 VOQ 该进入拥塞/该开始驱逐”

真正的数据移动始终发生在策略之后，而不是策略内部。
