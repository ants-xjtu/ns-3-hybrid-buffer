# 11. 运行时路径

本章不再按类划分，而是按“一个包在代码里怎么走”来组织。

## 1. 主要源码文件

- `src/traffic-control/model/traffic-manager.cc`
- `src/traffic-control/model/unified-virtual-output-queue.cc`
- `src/traffic-control/model/hybrid-virtual-output-queue.cc`
- `src/traffic-control/model/themis-virtual-output-queue.cc`
- `src/traffic-control/model/off-chip-buffer.cc`
- `src/traffic-control/model/on-chip-buffer.cc`
- `src/traffic-control/model/output-queue-manager.cc`
- `src/traffic-control/model/output-queue-disc.cc`
- `src/traffic-control/model/credit-scheduler.cc`

## 2. `SRAM_ONLY` 路径

先看最简单的一条时序：

```mermaid
sequenceDiagram
    participant TM as TrafficManager
    participant OCB as OnChipBuffer
    participant VOQ as VOQ
    participant OQ as OutputQueueManager/QueueDisc
    TM->>TM: CheckAdmission -> ENQUEUE_SRAM
    TM->>OCB: Write(item)
    TM->>VOQ: Enqueue(item)
    TM->>OQ: PacketEnqueued -> CreditRequest
    OQ->>TM: CreditReceived -> VOQ Dequeue
    TM->>OQ: Enqueue(item)
    TM->>OCB: Read(item)
    OCB-->>TM: ReadComplete(item)
    TM->>OQ: Run(); QueueDisc Dequeue -> NetDevice
```

这条图明确反映了当前调用顺序：`OnChipBuffer::Write()` 先于 VOQ enqueue，之后才由
`PacketEnqueued()` 请求 credit。这里没有 bundle、WCache 或 DRAM request，只有 admission、
VOQ dequeue、`OnChipBuffer::Read()` 和 `ReadComplete()` 组成的最短闭环。

这是最直接的一条路。

1. 新包进入 `TrafficManager::CheckAdmission()`。
2. admission policy 返回 `ENQUEUE_SRAM`。
3. `TrafficManager::PacketAdmissionChecked()` 调用：
   - `m_onChipBuffer->Write(item)`
   - `m_voqManager->Enqueue(item, voqId)`
   - `PacketEnqueued(item)`
4. `PacketEnqueued()` 触发目标端口 `OutputQueueManager::CreditRequest()`。
5. `OutputQueueManager::CreditGrant()` 把 credit 送回 `TrafficManager::CreditReceived()`。
6. 端口 credit scheduler 调用对应 VOQ 的 `DoDequeue()`。
7. `TrafficManager::PacketDequeued()`：
   - 更新 buffered 统计
   - 先把 item 送到端口 `OutputQueueManager::Enqueue(item)`
   - 再 `m_onChipBuffer->Read(item)`
8. `OnChipBuffer` 回调 `TrafficManager::ReadComplete(item)`。
9. `ReadComplete()` 调用 `oq_manager->Run()`，端口 queue disc 继续发包。

这条路径里没有 DRAM、WCache 或 bundle。

## 3. `DRAM_DIRECT` 路径

`DRAM_DIRECT` 与上一条路最大的区别，是入队时就进入 off-chip 语义：

```mermaid
sequenceDiagram
    participant TM as TrafficManager
    participant VOQ as Unified VOQ
    participant OQ as OutputQueueManager/QueueDisc
    participant OCB as OffChipBuffer
    participant SCH as DramRequestScheduler
    TM->>TM: CheckAdmission -> ENQUEUE_DRAM
    TM->>OCB: Alloc/append DramBundle; MapChannelId; Write(item)
    OCB->>SCH: chunked WRITE requests
    TM->>VOQ: Enqueue(item)
    OQ->>TM: CreditReceived(port, credit)
    TM->>VOQ: Dequeue(credit, items)
    TM->>OQ: PacketDequeued -> Enqueue(item)
    TM->>OCB: Read(item)
    OCB->>SCH: chunked READ requests
    SCH-->>OCB: RequestDone(last READ)
    OCB-->>TM: ReadComplete(item) for each bundle item
    TM->>OQ: Run(); QueueDisc sees TmReadComplete
    OQ-->>OQ: QueueDisc Dequeue -> NetDevice
```

这里要区分两个层次：VOQ 仍然按 packet 维护顺序，但 `OffChipBuffer` 侧真正操作的是
bundle 和 chunk request。`PacketDequeued()` 先把 item 放进端口 queue disc，再发起
`OffChipBuffer::Read()`；必须等整批 read request 在 `RequestDone()` 中收尾并回调
`ReadComplete()`，queue disc 才能发送。

这条路径的区别在于包可以在 admission 时直接走 DRAM。

1. `CheckAdmission()` 得到 `ENQUEUE_DRAM`。
2. `PacketAdmissionChecked()` 为该包找到或新建 `DramBundle`。
3. 给 packet 设置：
   - `DramBundleId`
   - `DramBundleOffset`
4. `bundle->AddOneItem(...)`
5. `voq->AttachDramBundle(bundle)`
6. `m_offChipBuffer->MapChannelId(bundle)`
7. `m_offChipBuffer->Write(item)`，进入 WCache + DRAM 异步写路径。
8. item 同时进入 VOQ。
9. 端口有 credit 后，VOQ 的 `DoDequeue()` 会按 `dramBundleId` 为边界，一次取出同 bundle 的 item。
10. `TrafficManager::PacketDequeued()` 把它们送到端口 queue disc，并调用 `m_offChipBuffer->Read(item)`。
11. `OffChipBuffer::RequestDone()` 在最后一块 READ 完成后，为 bundle 中的 item 逐个回调 `TrafficManager::ReadComplete(item)`。
12. `ReadComplete()` 再推动端口发送。

这条路径的关键是：VOQ 里看到的是 packet，DRAM 子系统看到的是 bundle。

## 4. `SRAM_EVICT_DRAM` 路径

真正把普通 hybrid 路径和 Themis 路径拉开差异的是下面两条代码路径：

```mermaid
flowchart TD
    A[PacketEnqueued / WCache chunk freed] --> B[CheckEviction -> EvictionControl]
    B --> C{Themis?}
    C -->|否| D{BBM 或 DT+Wcache BANDWIDTH_AWARE 且 SRAM_EVICT_DRAM?}
    D -->|否: DT/FIFO 等| E[Evict scheduler tree -> Hybrid VOQ::DoEvict]
    D -->|是| F[DoRankBasedPushout -> best Hybrid VOQ::Evict]
    E --> G[SecondaryQueue; item 仍暂为 SRAM]
    F --> G
    G --> H[TrafficManager::PacketEvicted]
    H --> I[Alloc bundle; free SRAM; OffChipBuffer::Write]
    J[Themis DRAM head + credit] --> K[Themis VOQ callback]
    K --> L[Block waiting port; start bundle readback]
    L --> M[OffChipBuffer RequestDone -> OnThemisBundleReadComplete]
    M --> N[rank overflow selection; survivors write to SRAM]
    N --> O[Unblock ports; CreditRequest]
    C -->|是| J
```

普通 `SRAM_EVICT_DRAM` 中 VOQ 先选出一批 SRAM item，随后
`TrafficManager::PacketEvicted()` 完成 bundle 绑定、SRAM 释放和 off-chip 写入。Themis
中队首 item 驻留在 DRAM 时，VOQ 不直接 dequeue，而是先请求 `TrafficManager` 触发 bundle
读回；读回完成后 bundle survivors 全部重新写入 SRAM，等待端口再取得 credit。

这条路径先入 SRAM，后续在拥塞时迁往 DRAM。

### 4.1 先入 SRAM

前半段与 `SRAM_ONLY` 一样：

- admission 返回 `ENQUEUE_SRAM`
- `OnChipBuffer::Write()`
- VOQ enqueue

### 4.2 进入拥塞

后续某个时刻：

1. `PacketEnqueued()` 或 WCache chunk 释放回调触发 `CheckEviction()`；普通 SRAM read 的
   `ReadComplete()` 本身不会重新触发 eviction check。
2. `EvictionControl::CheckEviction()` 检查 VOQ 状态。
3. 某些 VOQ 被标记为 `CONGEST`。

### 4.3 真正驱逐

接下来：

1. `TrafficManager::DoEvict()` 按 policy 分支：
   - DT/FIFO 等普通配置调用 evict scheduler tree；
   - BBM，或 `DT + WcachePolicy::BANDWIDTH_AWARE` 且模型为 `SRAM_EVICT_DRAM` 时调用
     `DoRankBasedPushout()`。
2. 普通 scheduler 选出一个 `HybridVirtualOutputQueue`；rank-based 分支直接选择 candidate
   rank 最小的拥塞 VOQ。
3. 选中的 VOQ 执行 `DoEvict(chunkSize, maxChunkNum, items)`：
   - 从 `PrimaryQueue` 取一批 SRAM item
   - 写入它们的 `WcacheChunckOccupy`
   - 把仍标记为 SRAM 的 item 压入 `SecondaryQueue`
4. `TrafficManager::PacketEvicted(items)`：
   - `AllocDramBundle()`
   - 为 item 设置 `DramBundleId` 和 offset
   - `bundle->AddOneItem(...)`
   - `MapChannelId(bundle)`
   - `m_onChipBuffer->Read(item, false)` 释放 SRAM 占用并暂时设为 `NOTINBUFFER`
   - `m_offChipBuffer->Write(item)` 将 location 设为 DRAM 并提交 chunk 写请求

### 4.4 后续出队

当该 VOQ 后续出队时：

- 如果 `GetNDramTotalBytes() == 0`，从 `PrimaryQueue` 取能放进 credit 的 SRAM item；这里
  不以 `State` 作为分支条件。
- 只要 VOQ 仍有 DRAM 字节，就从 `SecondaryQueue` 取队首 bundle，队首 size 大于 credit
  时返回失败。

因此，eviction 本质上是“VOQ 内部驻留位置迁移 + buffer 层异步写入”。

## 5. Themis 路径

Themis 与普通路径最关键的区别是：

- DRAM item 不能在 `ThemisVirtualOutputQueue::DoDequeue()` 里直接弹出。
- head 是 DRAM 包时，要先请求 bundle readback。

### 5.1 Themis enqueue

enqueue 仍从 `TrafficManager::PacketAdmissionChecked()` 进入，但会额外使用：

- `m_themisSramIndex`
- `m_themisHbmIndex`
- `m_themisOpenDramBundle`（LEGACY）或 `m_themisPortwiseStates[port].openBundle`
  （PORTWISE）

SRAM item 成功入队后会调用：

- `InsertThemisSramItem(item)`

DRAM item 则会被并入对应 open bundle，并维护 HBM rank 索引；bundle 满一个 DRAM buffer
后会 seal，后续 admission 使用新 bundle。

### 5.2 Themis dequeue

1. 端口有 credit。
2. credit scheduler 调用 `ThemisVirtualOutputQueue::DoDequeue()`。
3. 如果 head 在 SRAM：
   - 直接返回这个 item。
4. 如果 head 在 DRAM：
   - 调用 `m_headBundleReadRequest(head)`。
   - 由 `TrafficManager::RequestThemisHeadBundleRead(head)` 处理。

### 5.3 head bundle readback

`RequestThemisHeadBundleRead(head)` 会：

1. 根据 head 的 `DramBundleId` 找到 bundle。
2. 如果 bundle 已经在 readback，把当前 port/head 加入已有 context；否则在 head 属于 open
   bundle 时先 seal，再调用 `StartThemisBundleReadback(bundle, HEAD_DEQUEUE_READBACK, {port})`。
3. 把 head 加入 `m_themisPendingHeadItems`，并只 block 等待该 bundle 的 port。

### 5.4 readback 完成

`OffChipBuffer::RequestDone()` 识别到这是 Themis readback bundle 后，不逐个回调普通 `ReadComplete()`，而是：

- 调用 `TrafficManager::OnThemisBundleReadComplete(bundle, items)`

然后 `TrafficManager` 对两种 readback reason 执行同一套当前实现：

- rank-aware 选择 resident victim 和 incoming drop，保护等待的 head。
- 幸存 item 通过 `MoveItemToSram()`、清空 DRAM 元数据、`OnChipBuffer::Write()` 重新放回
  SRAM，并更新 HBM/SRAM 统计和索引。
- unblock 等待的端口，并向等待端口和被触及端口发 `CreditRequest()`；下一轮 credit 才
  会从 SRAM head 继续 dequeue。

### 5.5 swap-out / swap-in

普通路径里 eviction 只走 `PacketEvicted(items)`，而 Themis 在 `DoEvict()` 中会先判断：

- `ShouldStartThemisSwapOut()`
- `ShouldStartThemisSwapIn()`

LEGACY 以全局 SRAM buffered bytes 的 80%/50% 作为 swap-out/swap-in 水位；PORTWISE
按端口的 SRAM 占用和配置的 swap alpha 判断，并用 `m_themisPortwiseNextPort` round-robin
尝试端口。swap-out 不调用普通 VOQ `Evict()`，而是直接从 rank index 选 item 建 bundle；
swap-in 选择 HBM rank index 中的最低 rank bundle（open bundle 需要先 seal）并走上面的
bundle readback 状态机。

## 6. 小结

如果把这四条路径压成一句话：

- `SRAM_ONLY`：一切都在 SRAM 里闭环。
- `DRAM_DIRECT`：入队阶段就绑定 DRAM bundle。
- `SRAM_EVICT_DRAM`：先 SRAM，拥塞后迁往 DRAM。
- `THEMIS`：把普通 DRAM 路径再升级成“rank-aware + bundle readback”的状态机。
