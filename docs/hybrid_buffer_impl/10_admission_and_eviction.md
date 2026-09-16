# 10. Admission 与 Eviction 策略

本章以当前 policy 源码和 `TrafficManager` 的调用方式为准。Admission policy 产生一个
显式决定，eviction policy 决定是否触发后续动作；真正的 buffer 分配、读写、迁移和统计
收尾由 `TrafficManager`、VOQ 和 buffer 对象完成。

## 1. 主要源码文件

- `src/traffic-control/model/admission-control.h`
- `src/traffic-control/model/admission-control.cc`
- `src/traffic-control/model/{DT,bandwidth-aware,occamy,pushout,themis}-admission-control.cc`
- `src/traffic-control/model/eviction-control.h`
- `src/traffic-control/model/eviction-control.cc`
- `src/traffic-control/model/{DT,bandwidth-aware,occamy,pushout,themis}-eviction-control.cc`
- `src/traffic-control/model/proactive-eviction-threshold.{h,cc}`
- `src/traffic-control/model/traffic-manager.cc`
- `src/traffic-control/model/virtual-output-queue-manager.{h,cc}`

## 2. Admission 接口和调用边界

`AdmissionControl::CheckAdmission(item)` 只转调具体类的 `DoCheckAdmission()`。返回值是：

```cpp
struct AdmissionDecision {
    AdmissionCheckResult result;  // DROP / ENQUEUE_SRAM / ENQUEUE_DRAM
    DropClass dropClass;           // NONE / SRAM / DRAM / AQM
};
```

接受结果必须是 `ENQUEUE_SRAM` 或 `ENQUEUE_DRAM`，丢弃结果必须带明确的 `DropClass`。
`TrafficManager::PacketAdmissionChecked()` 根据结果执行写入和 VOQ 入队；丢弃时更新
对应的 SRAM、DRAM 或 AQM 统计。对 Themis，TM 还会在 policy 返回后再次检查 DRAM 资源，
并在 SRAM 入队前执行 rank-aware overflow 选择。

所有当前 admission 实现都会先比较该 VOQ 的 `GetNTotalBytes() + item->GetSize()` 和
`maxQueueSize`；超过上限返回 `DROP + AQM`。SRAM 和 WCache 的需求量都是按向上取整的
buffer/chunk 数计算。例外的顺序细节是 Themis 会在这个 AQM 判断前先生成并保存新 rank，
但结果仍然是 `DROP + AQM`。

## 3. DT admission

`DTAdmissionControl` 从聚合对象取得 `OnChipBuffer`、可用时的 `OffChipBuffer`、VOQ
manager 和 TM。它使用当前 traffic class 的 `dtDropAlpha`、VOQ 的
`STABLE/CONGEST` 状态以及 SRAM/WCache/DRAM 余量。它不会在 admission 中修改 VOQ 状态；
状态由 eviction policy 更新。

### 3.1 SRAM 条件

令 `r` 为本包需要的 SRAM buffer 数，`free` 为当前 SRAM 空闲数，`used` 为该 VOQ
已占用的 SRAM buffer 数，`alpha` 为 `GetPriorityDTDropAlpha(tc)`。代码接受 SRAM 的
条件是：

```text
free >= r && used + r < alpha * free
```

注意比较是严格的小于。若配置是 `AdmissionPolicy::SRAM_ONLY`，或者该 VOQ 设置了
`sramOnly`，条件失败就返回 `DROP + SRAM`；条件成功则在 packet 上写入 SRAM 占用并返回
`ENQUEUE_SRAM`。

### 3.2 HYBRID 下的状态和 DRAM 顺序

`DRAM_DIRECT` 配合 `AdmissionPolicy::HYBRID` 时：

- `STABLE`：只尝试上面的 SRAM 条件。SRAM 不满足时直接 `DROP + SRAM`，不会因为 stable
  状态自动改投 DRAM。
- `CONGEST`：先判断该包是否需要新 `DramBundle`。需要新 bundle 且没有空闲 DRAM
  buffer 时，直接返回 `DROP + DRAM`。
- 其余情况先尝试所需 WCache chunks。WCache 足够时写入 chunk 占用并返回
  `ENQUEUE_DRAM`。
- WCache 不足时仍会回退尝试 SRAM；回退成功返回 `ENQUEUE_SRAM`，否则返回
  `DROP + SRAM`。

因此“拥塞包总是进入 DRAM”并不准确：新 bundle 没有 DRAM slot 时直接按 DRAM 丢弃，
WCache 不足时则可能回退到 SRAM。实际 bundle 分配和 DRAM 写入发生在 TM 收到
`ENQUEUE_DRAM` 之后。

## 4. Bandwidth-aware（BBM）admission

`BandwidthAwareAdmissionControl` 保留 DT 的 AQM、protected queue 和 stable/SRAM 路径，
但在拥塞 VOQ 的 DRAM 路径上维护 rank。它读取 VOQ 的 `lastRank`、`step`，以及
`OffChipBuffer` 的 virtual time、已分配 WCache 数和 median rank。

当 `wcachePolicy == BANDWIDTH_AWARE` 且需要新 bundle 时：

1. 计算 `newRank = max(lastRank, virtualTime)`。
2. 如果空闲 WCache 高于已分配数，直接给 item 设置 `newRank`，并把 VOQ 的
   `lastRank` 更新为 `newRank + step`。
3. 否则只有 `newRank <= medianRank` 时才允许 DRAM 入队，并执行同样的 rank 更新。
4. rank 条件不满足时回退尝试 SRAM，失败则 `DROP + SRAM`。

已有 bundle 时，只要 WCache chunks 足够就复用该 bundle；bandwidth-aware 模式使用 bundle
rank，FIFO 模式把 item rank 设为 0。WCache 不足时同样回退 SRAM。最终的 bundle 分配、
WCache 记账和 DRAM 写入仍在 `TrafficManager::PacketAdmissionChecked()` 中完成。

`BandwidthAwareAdmissionControl` 的 `SRAM_ONLY` 分支仍使用当前 traffic class 的 DT
drop alpha；它本身不根据带宽权重改变 SRAM admission 门限。带宽权重的周期更新由 eviction
control 完成。

## 5. Occamy 与 Pushout admission

### 5.1 `OccamyAdmissionControl`

- 先做 `maxQueueSize` 检查，超过时 `DROP + AQM`。
- 只尝试 SRAM，不使用 DRAM。
- 源码当前固定使用 `GetPriorityDTDropAlpha(0)`，而不是 item 所属的 traffic class。
- SRAM 余量和 VOQ SRAM 占用满足同一个严格小于条件时返回 `ENQUEUE_SRAM`，否则
  `DROP + SRAM`。

### 5.2 `PushoutAdmissionControl`

- 先做 `maxQueueSize` 检查，超过时 `DROP + AQM`。
- 只检查全局 SRAM 空闲数是否足够本包；不使用 DT alpha，也不在 admission 中检查
  protected 标志。
- SRAM 足够返回 `ENQUEUE_SRAM`，否则 `DROP + SRAM`。

Pushout 的“腾挪”发生在 eviction control，而不是 admission control。

## 6. Themis admission

`ThemisAdmissionControl` 必须有 on-chip、off-chip、VOQ manager 和 TM。它先按 VOQ 递增
`lastRank`，再生成：

```text
rank = (trafficClass << 56) | sequence
```

然后执行 `maxQueueSize` 检查。对 `sramOnly` VOQ，或者当 item rank 小于该目的端口（legacy
时为全局）的 HBM 最小 rank 时，policy 返回 `ENQUEUE_SRAM` 并记录所需 SRAM buffer。
这里 policy 不先判断 SRAM 是否有空间；TM 随后调用 `SelectThemisOverflowVictims()`，
按 rank 在 resident SRAM item 和 incoming item 之间选择受害者，必要时才丢弃。

其余 item 走 DRAM admission：WCache chunks 不足返回 `DROP + DRAM`；需要新 bundle 而
没有空闲 DRAM bundle 也返回 `DROP + DRAM`；资源足够则记录 WCache chunks 并返回
`ENQUEUE_DRAM`。TM 之后按 legacy 全局或 portwise open bundle 建立/复用 bundle，并把
item 插入对应的 HBM rank index。

## 7. admission 决策关系图

下面的图列出各 policy 的共同 AQM 门和主要分支。

```mermaid
flowchart TD
    A[新 item] --> B{VOQ total + size > maxQueueSize?}
    B -->|是| AQ[DROP + AQM]
    B -->|否| P{policy}
    P --> DT[DT / BBM]
    DT --> S{SRAM_ONLY 或 sramOnly?}
    S -->|是| SR[SRAM 条件]
    S -->|否| ST{VOQ == STABLE?}
    ST -->|是| SR
    ST -->|否| DR[先尝试 DRAM；失败可回退 SRAM]
    SR -->|成功| ES[ENQUEUE_SRAM]
    SR -->|失败| DS[DROP + SRAM]
    DR -->|新 bundle 无 slot| DD[DROP + DRAM]
    DR -->|WCache 足够且 BBM rank 通过| ED[ENQUEUE_DRAM]
    DR -->|WCache 不足或 BBM rank 拒绝| FB{SRAM 回退?}
    FB -->|成功| ES4[ENQUEUE_SRAM]
    FB -->|失败| DS
    P --> OP[Occamy / Pushout]
    OP --> OQ{各自 SRAM 条件}
    OQ -->|成功| ES2[ENQUEUE_SRAM]
    OQ -->|失败| DS2[DROP + SRAM]
    P --> TH[Themis]
    TH --> R{protected 或 rank < HBM min rank?}
    R -->|是| ES3[ENQUEUE_SRAM，TM 处理 overflow]
    R -->|否| TD{WCache 与 DRAM bundle 可用?}
    TD -->|是| ED2[ENQUEUE_DRAM]
    TD -->|否| DD2[DROP + DRAM]
```

## 8. Eviction 接口和调用边界

`EvictionControl::CheckEviction()` 调用具体类的 `DoCheckEviction()`。只有返回 true 时，
才调用由 `TrafficManager::SetEvictionControl()` 注入的 `DoEvict()` callback。policy 可以
更新 VOQ 的状态、权重和 rank 辅助状态，但普通 packet 迁移不在 policy 内完成。

`TrafficManager::CheckEviction()` 在 `bufferModel != SRAM_ONLY` 时以 `ScheduleNow` 调用
该接口；SRAM-only 不会触发 eviction policy。

## 9. DT 和 BBM eviction

### 9.1 共同状态机

对非 `sramOnly` VOQ，DT/BBM 都使用 `STABLE`、`CONGEST` 两个状态：

```text
STABLE -> CONGEST  if sramBufferOccupy > alpha * sramRemain
                    && totalBytes > EvictLowTh
CONGEST -> STABLE  if totalBytes <= EvictLowTh
```

reactive 时 `alpha = GetPriorityDTEvictAlpha(tc)`。proactive 时使用 VOQ 的 `step` 经过
`CalculateProactiveDTEvictAlpha()` 转换后的 alpha。当前实现不会读取安装时保存的
`EvictHighTh`，因此它不是这段状态切换的第二个边界。`sramOnly` VOQ 会被跳过，保持其
当前状态。

### 9.2 per-VOQ weight 和 proactive alpha

当 `enablePerVoqBandwidthWeight` 为 true，控制器在到达字节与出队字节之和达到
`WeightUpdateTh`（默认 64 KiB）时更新 `step`，并清空该周期统计；空 VOQ 会把 last rank
重置为 0。编码值范围是 1 到 255；未初始化的 0 和越界值在 alpha 计算中采用保守值。

当前 `CalculateProactiveDTEvictAlpha()` 的实际分段是：

| `step` | proactive DT alpha |
| --- | --- |
| `[16, 32)` | `1/4` |
| `[32, 80)` | `1/2` |
| `0`、`[1, 16)`、`[80, 256)` 或更大 | `1` |

这和仍保留在源码中的 `CalculateProactiveEvictThreshold()` 字节门限函数不是同一条
当前主路径；DT/BBM eviction 使用的是 alpha 函数。

### 9.3 `DTEvictionControl`

如果配置是 `DT + WcachePolicy::BANDWIDTH_AWARE`，DT 控制器转入 bandwidth-aware 检查；
否则执行普通 DT 检查。普通检查在 `SRAM_EVICT_DRAM` 下只要有至少一个 DRAM bundle slot
和一整组 WCache chunks 可用，就允许 callback 进入 `TrafficManager::DoEvict()`；在
`DRAM_DIRECT` 下返回 false，因为 direct 模式只把新到达包导向 DRAM，不把 SRAM 包推出去。

普通 `DoEvict()` 随后使用 helper 创建的 SP/RR eviction tree，VOQ 的 `DoEvict()` 再判断
状态和队列是否真的可迁移。因此 policy 返回 true 不等于一定有 packet 被迁移。

### 9.4 `BandwidthAwareEvictionControl`

它使用 reactive 或 proactive alpha 完成同一状态切换；当
`enablePerVoqBandwidthWeight` 为 true 且周期字节达到 `WeightUpdateTh` 时，才更新
per-VOQ weight。该 flag 为 false 时不更新 weight，proactive 模式仍使用 VOQ 当前的
`step`（通常是初始值 0）计算 alpha。只有配置为 `SRAM_EVICT_DRAM` 且至少一个 VOQ
处于 `CONGEST` 时，才在 DRAM/WCache 资源足够时返回 true。之后 `TrafficManager` 走 rank-based pushout：
在拥塞、非 protected VOQ 中选择 `max(lastRank, virtualTime)` 最小的 VOQ，而不是使用普通
eviction tree；当 WCache 已达到已分配量且候选 rank 高于 median rank 时，rank-based
pushout 还会拒绝本次迁移。

## 10. Occamy 和 Pushout eviction

### 10.1 `OccamyEvictionControl`

每次检查时，对非 protected VOQ 直接用 `GetPriorityDTDropAlpha(tc)` 和 SRAM 余量设置
`STABLE/CONGEST`；它没有 DT 的 `EvictLowTh` 迟滞条件。只要至少有一个 DRAM buffer 和
足够容纳一个最大 DRAM bundle 的 WCache chunks，就返回 true。随后仍由普通 eviction
tree 和 VOQ `DoEvict()` 决定实际迁移。

### 10.2 `PushoutEvictionControl`

控制器先把所有非 protected VOQ 重置为 `STABLE`。当空闲 SRAM buffer 数大于默认水位
`LowFreeSramBuffers = 64` 时直接返回 false；低于或等于该水位时，选择一个候选：

1. 跳过 protected VOQ、primary queue 为空的 VOQ 和 SRAM 占用为 0 的 VOQ。
2. 优先选择 traffic class 数值最大的 VOQ。
3. traffic class 相同则选择 SRAM 占用最大的 VOQ。
4. 仍相同则选择 VOQ id 最小者。

没有候选，或 DRAM bundle/WCache 资源不足时返回 false；否则只把该 VOQ 设为 `CONGEST`
并返回 true，实际迁移仍由普通 eviction tree 完成。

## 11. Themis eviction 和 migration

`ThemisEvictionControl::DoCheckEviction()` 只调用 `TrafficManager::ShouldStartThemisMigration()`。
它不调用普通 VOQ `Evict()`。

### 11.1 legacy Themis

legacy 变体使用 TM 的全局 SRAM/HBM rank index 和一个 open DRAM bundle：

- swap-out：总 SRAM buffered bytes 超过 SRAM 总容量的 80%，且有 DRAM bundle 和一整组
  WCache chunks 可用，同时存在可迁移的非 protected SRAM item。
- swap-in：总 SRAM buffered bytes 低于 SRAM 总容量的 50%，且 HBM index 中存在可以
  readback 的 bundle。open bundle 会先 seal 后再读回。

`TrafficManager::DoEvict()` 先检查 swap-out，再检查 swap-in。swap-out 将按 SRAM rank
顺序选择 item 写入新 bundle；swap-in 通过 `StartThemisBundleReadback()` 异步读回，完成
后把 item 移回 SRAM，并解除等待端口。

### 11.2 portwise Themis

`themis-sbm-o<out>-i<in>` 为每个目的端口维护独立的 SRAM index、HBM index 和 open
bundle。令 `Qp` 为该端口各 traffic class 的 SRAM buffer occupancy 之和，`freeSram`
为全局空闲 SRAM buffer 数：

```text
开始 swap-out：Qp > swapOutAlpha * freeSram
开始 swap-in ：Qp < swapInAlpha  * freeSram
```

swap-out 还要求 DRAM bundle/WCache 资源足够；swap-in 选择该端口 HBM index 中的可读回
bundle。TM 从 `m_themisPortwiseNextPort` 开始轮询端口，先扫描 swap-out，再扫描
swap-in，成功后把下一次搜索起点移到下一个端口。

### 11.3 Themis admission 与 eviction 的配合

Themis admission 负责给 item 排 rank、选择 SRAM/DRAM 初步位置；TM 的 overflow selection
负责 SRAM 满时比较 incoming 和 resident rank；eviction/migration 负责 bundle 的异步
迁出、读回、VOQ 位置和统计更新。这也是 Themis 比普通 DT/BBM 更依赖 TM 全局状态的原因。

## 12. 策略对象与 `TrafficManager` 的边界

策略对象可以读取聚合的 TM、VOQ 和 buffer 状态，返回 admission 结果，设置 packet 的
SRAM/WCache occupancy，或更新状态、rank 和 `step` 辅助字段。但以下动作在当前实现中
由 TM、VOQ 或 buffer 完成：

- 分配/释放 `DramBundle`、SRAM buffer 和 WCache slot。
- 调用 `MemorySystem`、`OffChipBuffer::Write/Read` 或 `OnChipBuffer::Write/Read`。
- 更新全局 buffered/drop 统计。
- 运行 credit/eviction scheduler 和处理异步 read-complete callback。

## 13. 小结

当前主线可以按下面的边界理解：

- admission：返回 `DROP / ENQUEUE_SRAM / ENQUEUE_DRAM`，并在 drop 时说明 SRAM、DRAM 或 AQM 类别。
- eviction：更新 VOQ 状态/权重并决定是否触发 callback；Themis 则把迁移触发交给 TM 的全局 index 和 bundle 状态。
- `TrafficManager`：把决定落实为入队、丢弃、bundle 分配、迁移、读写和统计更新。
