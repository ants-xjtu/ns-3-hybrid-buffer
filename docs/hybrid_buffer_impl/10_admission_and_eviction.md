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
uint32_t port = item->GetPacket()->GetTmDstPort();
uint64_t minRank = tm->GetThemisHbmMinRank(port);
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

## 7. Per-VOQ bandwidth-weight proactive eviction

`BandwidthAwareEvictionControl` 和 `DTEvictionControl` 在 proactive 模式下使用 VOQ 的
带宽权重（内部编码字段仍名为 `step`）选择 eviction class。每个 class 对应一个 DT
系数 `alpha`，进入 `CONGEST` 的条件为：

```text
sramBufferOccupy > alpha * sramBufferRemain && totalBytes > EvictLowTh
```

`TrafficManagerConfig::enablePerVoqBandwidthWeight` 独立控制是否根据每个 VOQ 的周期
arrival/dequeue 统计计算带宽权重，不再由 WCache policy 隐式决定。variant 的默认规则是：
proactive trigger 或 bandwidth-aware WCache 任一启用时就开启该特性；普通 reactive FIFO
模式关闭。因此 `dt-proactive` 和 `bbm-bandwidth-agnostic` 虽然使用 FIFO WCache，也会更新
每个 VOQ 的带宽权重。

| 带宽权重编码 | eviction class 的 DT 系数 `alpha` |
|---|---|
| `[16, 32)` | `1/4` |
| `[32, 96)` | `1/2` |
| `0`、`[1, 16)` 或 `>= 96` | `1`（未初始化、最高 class 或越界时的保守回退） |

原有的 `CalculateProactiveEvictThreshold()` 字节门限计算函数仍然保留；主动驱逐主路径
使用新增的 `CalculateProactiveDTEvictAlpha()` 计算 class 系数。队列不高于
`EvictLowTh` 时保持或回到 `STABLE`；已经拥塞的队列仍保持到总长度回落至该低水位，
从而保留原有迟滞。

## 8. `ThemisEvictionControl`

Themis eviction 的特殊之处在于：

- 它不主要依赖普通 VOQ `Evict()`。
- legacy `themis` 配合 `TrafficManager` 中的全局：
  - `ShouldStartThemisSwapOut()`
  - `ShouldStartThemisSwapIn()`
  - SRAM/HBM rank 索引
- `themis-sbm-o<out>-i<in>` 则为每个目的端口维护独立的 SRAM/HBM rank 索引和 open bundle，
  `ShouldStartThemisMigration()` 逐端口检查迁出与迁入条件。

BM 名称中的 `out` 和 `in` 分别设置 swap-out 和 swap-in alpha，小数点以 `p` 编码，
且必须满足 `0 < in < out`。默认组合 `themis-sbm-o4-i0p125` 的门限是：

- swap-out：`Qp > 4 * freeSram`
- swap-in：`Qp < 0.125 * freeSram`

其中 `Qp` 是该目的端口下所有 traffic class 的 SRAM 占用之和；迁移调度以轮转端口作为
下一次搜索起点。`themis` 仍是 legacy 全局策略，只有显式选择参数化的 `themis-sbm-*` 才启用
上述 per-port 状态。

因此，在 Themis 路径里，policy 与 `TrafficManager` 的耦合度要明显高于普通 DT 路径。

## 9. 策略对象与 `TrafficManager` 的边界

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

## 10. 小结

当前主线中的策略对象可以概括为：

- admission
  - 给出 `DROP / ENQUEUE_SRAM / ENQUEUE_DRAM`
- eviction
  - 给出“哪些 VOQ 该进入拥塞/该开始驱逐”

真正的数据移动始终发生在策略之后，而不是策略内部。
