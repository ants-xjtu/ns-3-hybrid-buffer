# 08. Buffer 子系统

本章解释 `OnChipBuffer`、`OffChipBuffer`、`DramBundle` 和异步 DRAM 路径。

## 1. 主要源码文件

- `src/traffic-control/model/on-chip-buffer.h`
- `src/traffic-control/model/on-chip-buffer.cc`
- `src/traffic-control/model/off-chip-buffer.h`
- `src/traffic-control/model/off-chip-buffer.cc`
- `src/traffic-control/model/dram-bundle.h`
- `src/traffic-control/model/dram-bundle.cc`
- `src/traffic-control/model/dram-scheduler.h`
- `src/traffic-control/model/dram-scheduler.cc`

先看整体数据流，再往下读单个类会更容易：

![图 8-1：SRAM / WCache / DRAM 数据流](figures/08-buffer-dataflow.png)

这张图把 buffer 子系统拆成两条路径：左边是简单的 `OnChipBuffer` SRAM 读写闭环，右边是 `OffChipBuffer -> DramBundle -> DramRequestScheduler -> MemorySystem` 的异步 off-chip 路径。蓝色箭头偏控制关系，绿色块表示数据真正驻留的位置。

`MemorySystem` 如何驱动 Ramulator、tick 如何与 ns-3 事件交错，以及各层调度算法，
详见 [第 16 章](16_ramulator_ns3_integration.md)。本章侧重 buffer 和 bundle 的生命周期。

## 2. `OnChipBuffer`

### 2.1 角色

`OnChipBuffer` 是 SRAM 资源模型。它的接口很少：

- `Write(item)`
- `Read(item, bool toPort = true)`
- 容量、已分配数量查询
- read complete callback

`SramBufferOccupy` 由上游根据 packet size 预先计算，`OnChipBuffer` 只校验并累计这个
chunk 数；它不负责 admission，也不负责把 packet 放进 VOQ。

### 2.2 `Write()`

从 `on-chip-buffer.cc` 看，`Write()` 的职责主要是：

- 根据 packet 里已经算好的 `SramBufferOccupy` 更新分配计数。
- 把 packet `Location` 设为 `SRAM`。
- 触发 SRAM alloc / write done trace。

它不负责决定“该不该进 SRAM”；这个决策已经在 admission 层完成了。

核心代码就是：

```cpp
uint32_t bufferOccupy = item->GetPacket()->GetSramBufferOccupy();
m_stats.nAllocatedSramBuffer += bufferOccupy;
item->GetPacket()->SetLocation(Packet::Location::SRAM);
m_traceSramBufferAlloc(GetObject<Node>());
m_traceSramBufferWriteDone(bufferOccupy * bufferSize);
```

### 2.3 `Read()`

`Read(item, toPort)` 的职责是：

- 释放对应的 SRAM buffer 占用。
- 无论 `toPort` 是否为 `true`，都把 packet 的 `Location` 设为 `NOTINBUFFER` 并清零
  `SramBufferOccupy`。
- 触发 read done trace。
- 如果注册了 read complete callback，则回调上层。

在普通 dequeue 路径里，`toPort` 走默认值；在 eviction 路径里，`TrafficManager::PacketEvicted()` 会调用：

- `m_onChipBuffer->Read(item, false)`

也就是说，这里释放的是 SRAM 占用，而不是把 item 送到端口。

`toPort == false` 只抑制 read-complete callback；它不会保留 SRAM location。普通 eviction
随后由 `OffChipBuffer::Write()` 把同一个 packet 改成 `Location::DRAM`。

这在源码里体现得很直接：

```cpp
m_stats.nAllocatedSramBuffer -= bufferOccupy;
item->GetPacket()->SetSramBufferOccupy(0);
item->GetPacket()->SetLocation(Packet::Location::NOTINBUFFER);

if (!m_readComplete.IsNull() && toPort) {
    m_readComplete(item);
}
```

## 3. `OffChipBuffer`

### 3.1 角色

`OffChipBuffer` 不只是“DRAM 数组”，它同时刻画：

- WCache 占用。
- DRAM bundle 池。
- DRAM request scheduler。
- 与 `MemorySystem` 的 send / done callback。
- normal read complete。
- Themis bundle readback complete。

`OffChipBuffer` 的难点不在接口名，而在异步生命周期。先看这张时序图：

![图 8-2：`OffChipBuffer` 的读写与回调生命周期](figures/08-offchip-read-write-lifecycle.png)

读这张图时要把 `Write()`、`Read()` 和 `RequestDone()` 分开理解：前两个函数只是把 chunk 级 request 压给 scheduler，真正把 bundle 收尾、释放资源并触发上层 callback 的地方是 `RequestDone()`。

### 3.2 `Write(item)`

`Write()` 的关键步骤是：

1. 取 packet 上的：
   - `WcacheChunckOccupy`
   - `DramBundleId`
2. 找到对应 `DramBundle`。
3. 把 packet `Location` 设为 `DRAM`。
4. `AllocWCacheSlots(wcacheChunckOccupy)`。
5. 为每个 chunk 构造 `DramRequest::WRITE`：
   - `BufferId = dramBundleId`
   - `BaseAddr = bundle->GetBaseAddr()`
   - `Size = GetWcacheChunckSize()`
   - `ChannelId = bundle->GetChannelIdMap(offset + i)`
   - `Rank = packet->GetRank()`
6. 最后把请求压进 `m_scheduler->EnqueueReq(req)`。

每个 chunk batch 的最后一个 request 都带有 `MarkLastChunck()` 标记，以便 scheduler 的
request 计数按 packet 统计。WCache allocation 和 packet location 的更新在请求入 scheduler 前完成，并不等待
DRAM 写完成。

这里最重要的语义是：

- packet 在逻辑上已经变成 `Location::DRAM`。
- 但真实的 DRAM 写完是异步的，由 scheduler 和 memory system 决定。

决定这一点的核心代码是：

```cpp
item->GetPacket()->SetLocation(Packet::Location::DRAM);
AllocWCacheSlots(wcacheChunckOccupy);

for (uint32_t i = 0; i < wcacheChunckOccupy; i++) {
    Ptr<DramRequest> req = Create<DramRequest>();
    req->SetType(DramRequest::WRITE);
    req->SetBufferId(dramBundleId);
    req->SetChannelId(channelId);
    m_scheduler->EnqueueReq(req);
}
```

### 3.3 `Read(item)`

`Read()` 与 `Write()` 类似，也是按 chunk 为单位构造一组 `DramRequest::READ` 并压给 scheduler，
但不会重新分配 WCache，也不会在这里修改 packet location。

它不直接返回 item，而是等待 `RequestDone()` 收到最后一块完成之后，再统一收尾。

读路径的结构与写路径是对称的：

```cpp
for (uint32_t i = 0; i < wcacheChunckOccupy; i++) {
    Ptr<DramRequest> req = Create<DramRequest>();
    req->SetType(DramRequest::READ);
    req->SetBufferId(dramBundleId);
    req->SetChannelId(channelId);
    m_scheduler->EnqueueReq(req);
}
```

如果 scheduler 的地址表仍标记该 chunk 在 WCache 中，`DramRequestScheduler::EnqueueReq()`
会直接生成一个 `reqForward` 的完成事件，删除地址映射并释放一个 WCache chunk；否则
request 才进入 DRAM read queue。因而“异步读 DRAM”还包括 WCache 命中时的立即转发路径。

### 3.4 `AllocDramBundle()` / `FreeDramBundle()`

`OffChipBuffer` 内部维护两组 bundle 池：

- `m_freeDramBundleBuffer`
- `m_allocatedDramBundleBuffer`

`AllocDramBundle()` 会：

- 从 free pool 取一个 bundle id，再创建并初始化 `DramBundle`。
- 放入 allocated map。
- 增加 `m_nAllocatedDramBuffer`。
- 触发 DRAM alloc trace。

`FreeDramBundle()` 会：

- `bundle->CleanUp()`
- 从 allocated map 清掉引用。
- 放回 free pool。
- 扣减 `m_nAllocatedDramBuffer`。
- 触发 DRAM free trace。

因此，bundle 是当前主线里 DRAM 资源分配的最小管理单位。

这一点在 `AllocDramBundle()` 里很清楚：

```cpp
uint32_t id = m_freeDramBundleBuffer.front();
m_freeDramBundleBuffer.pop_front();
Ptr<DramBundle> bundle = Create<DramBundle>();
bundle->SetDramBundleId(id);
m_allocatedDramBundleBuffer[id] = bundle;
m_stats.m_nAllocatedDramBuffer += 1;
```

### 3.5 `MapChannelId(bundle)`

`MapChannelId()` 用 bundle 的 offset 区间为 chunk 分配 channel。当前实现是：

- 读取 `channelNum = m_memorySystem->GetNDramChannel()`
- 从 `bundle->GetNextMapOffset()` 到 `GetNextOffset()` 逐 chunk 映射
- 用 `rand() % channelNum` 选择 channel
- 通过 `MarkChannelUsed()` 避免在同 bundle 内重复使用已标记 channel，并推进
  `NextMapOffset`

这里的重点不是精确建模 DRAM 控制器，而是给每个 chunk 一个 channel 归属，供后续 request 下发时使用。

当前映射策略就是：

```cpp
for (uint32_t off = mapOffsetStart; off < nextOffset; off++) {
    uint32_t id = rand() % channelNum;
    while (bundle->IsChannelUsed(id)) {
        id = rand() % channelNum;
    }
    bundle->MarkChannelUsed(id);
    bundle->SetChannelIdMap(off, id);
    bundle->SetNextMapOffset(off + 1);
}
```

## 4. `RequestDone()`：异步收尾

`OffChipBuffer::RequestDone(FinishedRequest req)` 是 off-chip 路径真正的收尾核心。

### 4.1 READ 完成

当 `req.type == READ`：

1. 找到对应 bundle。
2. `bundle->Free(req.size)`。
3. 如果 bundle `CurrentSize == 0`，说明这一整批请求已经完成。

然后再分两种情况：

- 如果该 bundle id 在 `m_themisReadbackBundles`：
  - 触发 `m_themisReadbackComplete(bundle, items)`。
  - 再 `FreeDramBundle(bundle)`。
- 否则：
  - 先 `FreeDramBundle(bundle)`。
  - 再遍历 bundle 里的 item，逐个：
    - 写入 `Arrive/Depart`
    - `SetLocation(NOTINBUFFER)`
    - 清空 `DramBundleId`、`Offset`、`WcacheChunckOccupy`
    - 调用 `m_readComplete(item)`

这说明：

- 普通 DRAM dequeue 的完成粒度是“整个 bundle read 完毕之后逐个回调 item”。
- Themis readback 的完成粒度是“整个 bundle read 完毕后先回调 bundle 级逻辑”。

Themis 分支的 callback 发生在 `FreeDramBundle()` 之前，使 `TrafficManager` 可以在回调中
读取 bundle 内容、更新 VOQ/索引并把 item 写回 SRAM。普通分支则先释放 bundle，再逐个调用
`m_readComplete()`；此时 `OffChipBuffer` 已清理 bundle 的 allocated map 和 bundle 内部状态。

关键分支就是：

```cpp
if (m_themisReadbackBundles.count(id)) {
    m_themisReadbackComplete(bundle, items);
    FreeDramBundle(bundle);
} else {
    FreeDramBundle(bundle);
    for (auto &item : items) {
        item->GetPacket()->SetLocation(Packet::Location::NOTINBUFFER);
        m_readComplete(item);
    }
}
```

### 4.2 WRITE 完成

当 `req.type == WRITE`：

- 只做 trace：`m_traceDramBufferWriteDone(req.size)`

write 完成本身不直接回调 `TrafficManager`，因为对主线来说，包写入 DRAM 后并不会马上进入发送路径。
WCache chunk 通常在 scheduler 成功发出 write request 时由 `FreeWCacheSlots()` 释放，而不是
等待 `RequestDone(WRITE)`；后者只负责 DRAM write-done trace。

### 4.3 `DramRequestScheduler` 的请求选择

`DramRequestScheduler` 维护独立的 read queue、按 rank 排序的 write priority queue，以及
`(channel, base address)` 到 WCache 的地址表。调度时优先尝试 read queue；没有待读请求时
才从 write queue 选最小 rank 的请求。write request 发出后更新 virtual time、删除地址
映射并调用 `FreeWCacheSlots()`；MemorySystem 的 send/done callback 再驱动后续调度。

## 5. WCache 管理

### 5.1 `AllocWCacheSlots(num)`

这个函数会：

- `m_nAllocatedWcacheChunck += num`
- 触发 WCache alloc trace
- 立刻触发一次 write done trace

### 5.2 `FreeWCacheSlots()`

这个函数每次释放一个 chunk：

- `m_nAllocatedWcacheChunck -= 1`
- 触发 WCache free trace
- 触发一次 read done trace

然后它还有一个关键动作：

- 如果剩余 WCache 容量已经至少等于一个 DRAM buffer 大小，则调用 `m_evictNextBatch()`

这个 callback 在 `TrafficManager::SetOffChipBuffer()` 中注册，目标函数是
`TrafficManager::CheckEviction()`；它只发起一次新的 eviction 检查，不直接选择 VOQ 或
搬运 packet。

这解释了为什么 `OffChipBuffer` 会持有一个 eviction callback：off-chip 路径释放出足够 WCache 后，会主动通知上层“可以继续尝试驱逐下一批”。

源码中的判断是：

```cpp
if (GetNFreeWcacheCunck() * GetWcacheChunckSize() >= GetOffChipBufferSize()) {
    m_evictNextBatch();
}
```

## 6. `DramBundle` 的意义

当前主线没有把 DRAM 建模为“每包一个独立地址槽”，而是通过 `DramBundle` 聚合多个 item。bundle 保存的关键信息包括：

- `DramBundleId`
- `BaseAddr`
- `NextOffset`
- `CurrentSize`
- `WcacheChunckOccupy`
- rank
- item 列表
- offset -> channel 映射

其中 `CurrentSize` 以 chunk size 为单位累计的字节数，`NextOffset`、
`WcacheChunckOccupy` 和 `NextMapOffset` 以 chunk 为单位。bundle `CleanUp()` 时会清空 item、
尺寸、offset、channel 映射和 rank，随后回收到 free id pool。

这让当前实现可以：

- 把多个 packet 作为一个 DRAM buffer 批处理。
- 让 dequeue 时以 bundle 为单位读回。
- 让 Themis 以 bundle 为单位做 HBM rank 索引。

## 7. 小结

从代码上看，当前 buffer 子系统的分层非常明确：

- `OnChipBuffer`
  - 只负责 SRAM 占用和 read complete。
- `OffChipBuffer`
  - 负责 WCache、bundle、scheduler、memory system 和异步回调。
- `DramBundle`
  - 负责把一批 item 组织成一个 off-chip 管理单元。

因此，DRAM 路径的关键不在单个 packet，而在“bundle + async request completion”。
