# 07. VOQ 子系统

本章结合 VOQ 相关源码，解释当前主线里“一个 VOQ 到底是什么，它如何出队，它何时能被驱逐”。

## 1. 主要源码文件

- `src/traffic-control/model/virtual-output-queue.h`
- `src/traffic-control/model/virtual-output-queue.cc`
- `src/traffic-control/model/virtual-output-queue-manager.h`
- `src/traffic-control/model/virtual-output-queue-manager.cc`
- `src/traffic-control/model/unified-virtual-output-queue.cc`
- `src/traffic-control/model/hybrid-virtual-output-queue.cc`
- `src/traffic-control/model/themis-virtual-output-queue.cc`
- `src/traffic-control/model/themis-fifo-queue.cc`

## 2. `VirtualOutputQueue`：统一接口

`VirtualOutputQueue` 是所有 VOQ 的抽象基类。公共接口包括：

- `Enqueue(item)`
- `Dequeue(credit, items)`
- `Evict(chunkSize, maxChunkNum, items)`
- `DropBeforeEnqueue(item)`
- `DropBufferedSramItem(item)`
- `DropBufferedDramItem(item, removeDramBuffer)`
- `MoveItemToDram(item, newDramBuffer)`
- `MoveItemToSram(item, removeDramBuffer)`
- `AttachDramBundle(bundle)`

这些 public 方法内部再分别调用：

- `DoEnqueue`
- `DoDequeue`
- `DoEvict`

也就是说：

- 基类负责统计和通用状态维护。
- 子类负责具体排队、出队、驱逐行为。

但“基类负责统计”有一个边界：`Enqueue()` 只有在子类 `DoEnqueue()` 返回成功时才更新
队列统计；`DropBeforeEnqueue()`、`DropBufferedSramItem()` 和
`DropBufferedDramItem()` 则分别记录到达/丢弃统计。Themis 在 DRAM 队头触发读回时还会利用
`Dequeue()` 的特殊返回约定：子类可以返回 `true` 但不向 `items` 添加元素，表示端口已经被
读回请求阻塞，基类因此不会错误地扣减 VOQ 中的包。

这个分层在基类里直接表现为：

```cpp
bool success = DoEnqueue(item);
bool success = DoDequeue(credit, items);
bool success = DoEvict(chunckSize, maxChunckNum, items);
```

## 3. 关键状态

### 3.1 `Stats`

基类 `Stats` 同时维护：

- `nSramTotalBytes` / `nTotalBytes`
- `nSramTotalPackets` / `nTotalPackets`
- `nSramBufferOccupy` / `nDramBufferOccupy`
- drop / enqueue / dequeue / arrival 计数
- 周期统计
- `lastRank`
- `step`

因此，VOQ 不只是一个队列容器，而是一个带着大量状态和统计的对象。

### 3.2 `State`

VOQ 有两个状态：

- `STABLE`
- `CONGEST`

eviction policy 不直接搬数据，而是先把 VOQ 置成 `CONGEST`，后续 `DoEvict()` 才会真正迁走包。

### 3.3 DRAM bundle 指针

基类维护：

- `m_lastDramBundle`

这让 VOQ 可以记住最近关联的 off-chip bundle，而不需要每次都从外部重新查找。

## 4. 基类里真正做了什么

`virtual-output-queue.cc` 中的基类逻辑主要负责：

- 更新各种统计值。
- 调用子类的 `DoEnqueue/DoDequeue/DoEvict`。
- 在 `MoveItemToDram()` 和 `MoveItemToSram()` 中同步 VOQ 自身的 SRAM/DRAM 占用。

特别是：

- `MoveItemToDram()`
  - 断言 packet 当前在 SRAM。
  - 扣减 VOQ 的 SRAM 统计。
  - 如果这是一个新 DRAM bundle，增加 VOQ 的 DRAM bundle 计数并触发 eviction trace。
- `MoveItemToSram()`
  - 断言 packet 当前在 DRAM。
  - 增加 SRAM 统计。
  - 如有需要扣减 DRAM buffer 占用。

这两个迁移函数不会设置 packet 的 `Location`、bundle id 或 offset；调用者必须在底层 buffer
操作前后完成这些字段的更新。当前 Themis swap-out 在调用 `MoveItemToDram()` 后显式设置
`Location::DRAM`，Themis readback 在 `MoveItemToSram()` 后调用 `OnChipBuffer::Write()` 并显式
恢复 `Location::SRAM`。

这意味着驻留位置的迁移并不是单靠 packet 字段更新完成的，VOQ 自身的统计也必须同步。

例如 `MoveItemToDram()` 的核心逻辑就是：

```cpp
m_stats.nSramTotalBytes -= item->GetSize();
m_stats.nSramTotalPackets -= 1;
m_stats.nSramBufferOccupy -= item->GetPacket()->GetSramBufferOccupy();
```

## 5. `UnifiedVirtualOutputQueue`

进入具体实现之前，先把三类 VOQ 的内部结构放在一起看：

![图 7-1：三类 VOQ 结构对比](figures/07-voq-type-comparison.png)

这张图的重点不是字段数量，而是出队语义差异：`Unified` 只有一条主队列，`Hybrid` 明确拆成 SRAM/DRAM 两条内部队列，而 `Themis` 在 head 指向 DRAM 时不会直接 dequeue，而是先请求 bundle readback。

### 5.1 适用场景

`UnifiedVirtualOutputQueue` 用在：

- `SRAM_ONLY`
- `DRAM_DIRECT`

它的特点是只有一条主队列，SRAM 和 DRAM item 共存在里面。

### 5.2 `DoEnqueue()`

源码里 `DoEnqueue()` 只要求：

- `item->GetPacket()->GetLocation() != NOTINBUFFER`

然后把 item 直接压入 `PrimaryQueue`。

因此，这个类不关心 item 是从 SRAM 还是 DRAM 来的，只要求它已经被某个 buffer 接收。

它的 `DoEnqueue()` 几乎就是：

```cpp
NS_ASSERT_MSG(item->GetPacket()->GetLocation() != Packet::Location::NOTINBUFFER, ...);
Ptr<InternalQueue> queue = GetPrimaryQueue();
return queue->Enqueue(item);
```

### 5.3 `DoDequeue()`

`DoDequeue(credit, items)` 的逻辑分两支：

- 如果队首在 SRAM：
  - 连续取所有“仍在 SRAM 且 size <= credit”的 item。
- 如果队首在 DRAM：
  - 只取同一个 `dramBundleId` 的连续 item。

这说明 unified VOQ 的出队粒度遵循两个原则：

- SRAM 可按 packet 连续发。
- DRAM 要按 bundle 成组拉出。

最关键的分支是：

```cpp
if (head->GetPacket()->GetLocation() == Packet::Location::SRAM) {
    while (head && head->GetPacket()->GetLocation() == Packet::Location::SRAM
           && head->GetSize() <= credit) {
        credit -= head->GetSize();
        items.emplace_back(queue->Dequeue());
        head = queue->Peek();
    }
} else if (head->GetPacket()->GetLocation() == Packet::Location::DRAM) {
    while (head && head->GetPacket()->GetLocation() == Packet::Location::DRAM
           && head->GetPacket()->GetDramBundleId() == dramBundleId
           && head->GetSize() <= credit) {
        credit -= head->GetSize();
        items.emplace_back(queue->Dequeue());
        head = queue->Peek();
    }
}
```

### 5.4 `DoEvict()`

`DoEvict()` 在当前实现里几乎是空壳：

- 拿到 `EvictQueue`
- 如果为空就返回 `false`
- 否则直接返回 `true`

它没有像 `HybridVirtualOutputQueue` 那样主动搬运 item。原因也很直接：这个类对应的不是“先 SRAM 再 eviction”的主路径。

## 6. `HybridVirtualOutputQueue`

### 6.1 队列结构

`HybridVirtualOutputQueue` 有两条内部队列：

- `PrimaryQueue`
  - SRAM resident item
- `SecondaryQueue`
  - 已经被驱逐到 DRAM 的 item

### 6.2 `DoEnqueue()`

源码强制要求：

- 新进入该 VOQ 的 item 必须在 SRAM

因此 `HybridVirtualOutputQueue` 的假设是：

- 正常 admission 先入 SRAM。
- DRAM item 只能来自后续 eviction。

这个假设在源码里被强制成断言：

```cpp
NS_ASSERT_MSG(item->GetPacket()->GetLocation() == Packet::Location::SRAM,
    "HybridVirtualOutputQueue::DoEnqueue: only enqueue sram packets");
```

### 6.3 `DoDequeue()`

`DoDequeue()` 的实际分支只由 VOQ 当前 DRAM 字节数决定；`State` 在这个函数里只用于
stall trace 文本，不改变选择逻辑。

#### SRAM 出队分支

如果 `GetNDramTotalBytes() == 0`，就从 `PrimaryQueue` 连续取所有能放进当前 credit 的
SRAM item。

#### DRAM 出队分支

否则（只要 VOQ 仍有 DRAM 字节）：

- 直接从 `SecondaryQueue` 的队首取。
- 如果队首 item 大于当前 credit，立即返回 `false`，不会消耗 credit。
- 以 `dramBundleId` 为边界，把属于同一个 bundle 的 item 一次性全部取出。

通过队首检查和循环中的断言，bundle 出队要求整批 item 都能由本次 credit 覆盖；循环不
跨 bundle。

对应代码是：

```cpp
if (head->GetSize() > credit) {
    return false;
}
while (head && head->GetPacket()->GetDramBundleId() == dramBundleId) {
    NS_ASSERT_MSG(credit >= head->GetSize(), "HybridVirtualOutputQueue::DoDequeue: credit overflow");
    credit -= head->GetSize();
    items.emplace_back(queue->Dequeue());
    head = queue->Peek();
}
```

### 6.4 `DoEvict()`

`HybridVirtualOutputQueue::DoEvict()` 的动作很适合配合一张图理解：

![图 7-2：`HybridVirtualOutputQueue` 的 eviction 迁移](figures/07-hybrid-voq-eviction.png)

读图时要注意，这里发生的只是 VOQ 内部的选择和排队：item 从 `PrimaryQueue` 弹出后进入
`SecondaryQueue`，同时写上 `WcacheChunckOccupy`，但 packet 此时仍保持
`Location::SRAM`。`VirtualOutputQueue::Evict()` 随后扣减 VOQ 的 SRAM 统计并增加一个
DRAM bundle 计数；真正的 bundle 分配、SRAM 释放、设置 DRAM 位置和 DRAM 写请求仍然在
`TrafficManager::PacketEvicted()` 里完成。

这是当前普通 eviction 路径里最关键的 VOQ 代码。

它的条件是：

- `GetState() != STABLE`
- `!GetSramOnlyFlag()`
- `PrimaryQueue` 非空

然后它会：

1. 从 `PrimaryQueue` 的 head 开始取 item。
2. 用 `chunkOccupy = ceil(size / chunkSize)` 估算每个 item 占多少 WCache chunk。
3. 只要累计 chunk 不超过 `maxChunkNum`，就持续把 item 从 `PrimaryQueue` 弹出。
4. 为每个 item 写 `SetWcacheChunckOccupy(chunkOccupy)`。
5. 最后把这些 item 全部压入 `SecondaryQueue`。

因此，VOQ 层的“evict”只是：

- 从 SRAM 子队列移走一批 item。
- 把这些仍标记为 SRAM 的 item 放入等待 DRAM 写入的子队列。

真正的 bundle 分配、SRAM 释放、DRAM 写入仍由 `TrafficManager::PacketEvicted()` 完成。

VOQ 侧真正“搬 item”的代码是：

```cpp
while (head && chunckOccupy + totalChunck <= maxChunckNum) {
    head->GetPacket()->SetWcacheChunckOccupy(chunckOccupy);
    totalChunck += chunckOccupy;
    items.emplace_back(sramQueue->Dequeue());
    head = sramQueue->Peek();
}

for (auto &item : items) {
    dramQueue->Enqueue(item);
}
```

## 7. `ThemisVirtualOutputQueue`

### 7.1 设计重点

`ThemisVirtualOutputQueue` 的特别之处不在于它内部有多复杂，而在于它把“head 在 DRAM 时怎么办”的决策回交给 `TrafficManager`。

### 7.2 `DoEnqueue()`

与 unified 类似：

- 只要求 item 已在 SRAM 或 DRAM 中。
- 直接进 `PrimaryQueue`。

### 7.3 `DoDequeue()`

这里分两支：

- 如果 head 在 SRAM：
  - 只取一个 item。
- 如果 head 在 DRAM：
  - 不能直接 dequeue。
  - 调用 `m_headBundleReadRequest(head)`。
  - 返回这个 callback 的结果；成功时是 `true + 空 items`，由上层把它解释为端口阻塞，
    并不会从队列删除 head。

SRAM head 只有在 `head->GetSize() <= credit` 时才会取出一个 item。DRAM head 的第一次
成功请求会记录 `m_pendingDramHead` 并增加一次 DRAM unique dequeue 计数；同一个 head 的
重复调度不会重复计数。

也就是说，Themis VOQ 在 head 指向 DRAM 包时，并不把 item 从队列里弹出，而是先请求 `TrafficManager` 启动 bundle readback。

对应源码是：

```cpp
if (head->GetPacket()->GetLocation() == Packet::Location::SRAM) {
    credit -= head->GetSize();
    items.emplace_back(queue->Dequeue());
    return true;
}

if (head->GetPacket()->GetLocation() == Packet::Location::DRAM) {
    bool blocked = m_headBundleReadRequest(ConstCast<QueueDiscItem>(head));
    return blocked; // true + empty items means port-block sentinel
}
```

### 7.4 `DoEvict()`

当前直接返回 `false`。

原因是 Themis 的 swap-out / swap-in 并不复用普通 VOQ 的 `Evict()` 机制，而是由
`TrafficManager` 的额外状态机控制。读回完成后 item 仍在同一个 `PrimaryQueue` 中，
不会由 `ThemisVirtualOutputQueue::DoEvict()` 搬入第二条队列。

## 8. `ThemisFifoQueue`

`ThemisVirtualOutputQueue` 默认把 `PrimaryQueue` 配成 `ThemisFifoQueue`。它除了普通 FIFO
操作外，还提供 `RemoveItem()`，供 rank-aware overflow 处理删除非队首 SRAM/DRAM item；
队列本身不启动读回，读回仍由 VOQ callback 转给 `TrafficManager`。

## 9. 小结

三类 VOQ 的分工可以总结为：

- `UnifiedVirtualOutputQueue`
  - 一条主队列，适合 `SRAM_ONLY` / `DRAM_DIRECT`。
- `HybridVirtualOutputQueue`
  - 两条内部队列，适合“先 SRAM，再 eviction 到 DRAM”。
- `ThemisVirtualOutputQueue`
  - 一条 `ThemisFifoQueue` 主队列；SRAM head 只取一个，DRAM head 不直接 dequeue，而是
    请求 bundle readback，并以 `true + empty items` 阻塞端口。

这也是为什么 `TrafficManagerHelper::Install()` 里必须先根据 `bufferModel` / `bmPolicy` 选对 VOQ 类型。
