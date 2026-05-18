# 11. 运行时路径

本章不再按类划分，而是按“一个包在代码里怎么走”来组织。

## 1. 主要源码文件

- `src/traffic-control/model/traffic-manager.cc`
- `src/traffic-control/model/unified-virtual-output-queue.cc`
- `src/traffic-control/model/hybrid-virtual-output-queue.cc`
- `src/traffic-control/model/themis-virtual-output-queue.cc`
- `src/traffic-control/model/off-chip-buffer.cc`

## 2. `SRAM_ONLY` 路径

先看最简单的一条时序：

![图 11-1：`SRAM_ONLY` 运行时序](figures/11-sram-only-sequence.png)

这张图里没有 bundle、WCache 或 DRAM request，只有 admission、VOQ dequeue、`OnChipBuffer::Read()` 和 `ReadComplete()` 组成的最短闭环。后面几条路径都可以看成是在这条主线上插入更多状态和异步阶段。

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

![图 11-2：`DRAM_DIRECT` 运行时序](figures/11-dram-direct-sequence.png)

读这张图时要注意两个层次：VOQ 仍然按 packet 维护顺序，但 `OffChipBuffer` 侧真正操作的是 bundle 和 chunk request；因此 dequeue 之后并不会立即发送，而是要等整批 read request 在 `RequestDone()` 中收尾。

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

真正把普通 hybrid 路径和 Themis 路径拉开差异的是下面这张图：

![图 11-3：普通 eviction 与 Themis 特殊路径](figures/11-evict-and-themis-sequence.png)

上半部分是普通 `SRAM_EVICT_DRAM`：VOQ 先选出一批 SRAM item，随后 `TrafficManager::PacketEvicted()` 完成 bundle 绑定、SRAM 释放和 off-chip 写入。下半部分是 Themis 的 head-readback：当队首 item 驻留在 DRAM 时，VOQ 不直接 dequeue，而是先请求 `TrafficManager` 触发 bundle 读回。

这条路径先入 SRAM，后续在拥塞时迁往 DRAM。

### 4.1 先入 SRAM

前半段与 `SRAM_ONLY` 一样：

- admission 返回 `ENQUEUE_SRAM`
- `OnChipBuffer::Write()`
- VOQ enqueue

### 4.2 进入拥塞

后续某个时刻：

1. `PacketEnqueued()` 或 `ReadComplete()` 调用 `CheckEviction()`。
2. `EvictionControl::CheckEviction()` 检查 VOQ 状态。
3. 某些 VOQ 被标记为 `CONGEST`。

### 4.3 真正驱逐

接下来：

1. `TrafficManager::DoEvict()` 调用 evict scheduler。
2. scheduler 选出一个 `HybridVirtualOutputQueue`。
3. VOQ 的 `DoEvict(chunkSize, maxChunkNum, items)`：
   - 从 `PrimaryQueue` 取一批 SRAM item
   - 写入它们的 `WcacheChunckOccupy`
   - 把 item 压入 `SecondaryQueue`
4. `TrafficManager::PacketEvicted(items)`：
   - `AllocDramBundle()`
   - 为 item 设置 `DramBundleId` 和 offset
   - `bundle->AddOneItem(...)`
   - `MapChannelId(bundle)`
   - `m_onChipBuffer->Read(item, false)` 释放 SRAM 占用
   - `m_offChipBuffer->Write(item)` 把 item 真正写入 DRAM

### 4.4 后续出队

当该 VOQ 后续出队时：

- 如果 VOQ 仍是 `STABLE` 且没有 DRAM item，先从 `PrimaryQueue` 取 SRAM item。
- 否则从 `SecondaryQueue` 取同一个 bundle 的 DRAM item。

因此，eviction 本质上是“VOQ 内部驻留位置迁移 + buffer 层异步写入”。

## 5. Themis 路径

Themis 与普通路径最关键的区别是：

- DRAM item 不能在 `ThemisVirtualOutputQueue::DoDequeue()` 里直接弹出。
- head 是 DRAM 包时，要先请求 bundle readback。

### 5.1 Themis enqueue

enqueue 仍从 `TrafficManager::PacketAdmissionChecked()` 进入，但会额外使用：

- `m_themisSramIndex`
- `m_themisHbmIndex`
- `m_themisOpenDramBundle`

SRAM item 成功入队后会调用：

- `InsertThemisSramItem(item)`

DRAM item 则会被并入 open bundle，并维护 HBM rank 索引。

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
2. 调用 `StartThemisBundleReadback(bundle, HEAD_DEQUEUE_READBACK, {port})`。
3. 同时 block 这个 port，防止重复调度。

### 5.4 readback 完成

`OffChipBuffer::RequestDone()` 识别到这是 Themis readback bundle 后，不逐个回调普通 `ReadComplete()`，而是：

- 调用 `TrafficManager::OnThemisBundleReadComplete(bundle, items)`

然后 `TrafficManager` 再根据 readback reason：

- 把 item 从 DRAM 重新放回 SRAM 或准备发送。
- 更新 HBM/SRAM 统计和索引。
- unblock 等待的端口。

### 5.5 swap-out / swap-in

普通路径里 eviction 只走 `PacketEvicted(items)`，而 Themis 在 `DoEvict()` 中会先判断：

- `ShouldStartThemisSwapOut()`
- `ShouldStartThemisSwapIn()`

也就是说，Themis 的“何时迁出 SRAM、何时从 HBM 拉回”都在 `TrafficManager` 里多维护了一套状态机。

## 6. 小结

如果把这四条路径压成一句话：

- `SRAM_ONLY`：一切都在 SRAM 里闭环。
- `DRAM_DIRECT`：入队阶段就绑定 DRAM bundle。
- `SRAM_EVICT_DRAM`：先 SRAM，拥塞后迁往 DRAM。
- `THEMIS`：把普通 DRAM 路径再升级成“rank-aware + bundle readback”的状态机。
