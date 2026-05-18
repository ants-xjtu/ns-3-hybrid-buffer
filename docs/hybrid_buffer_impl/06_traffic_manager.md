# 06. `TrafficManager` 总控实现

本章只围绕 `TrafficManager` 讲代码，不讨论外层 helper。

## 1. 主要源码文件

- `src/traffic-control/model/traffic-manager.h`
- `src/traffic-control/model/traffic-manager.cc`

## 2. 对象职责

`TrafficManager` 是整个交换机 traffic manager 的中枢。它内部持有：

- `OnChipBuffer`
- `OffChipBuffer`
- `AdmissionControl`
- `EvictionControl`
- `VirtualOutputQueueManager`
- 一组 `OutputQueueManager`
- 一组 credit scheduler
- 一棵 evict scheduler

它负责把这些对象连接成一条完整路径：

- admission
- enqueue
- dequeue
- read complete
- eviction
- Themis 的额外 swap-out / swap-in

先用一张控制流图把这一章的主线钉住：

![图 6-1：`TrafficManager` 核心控制流](figures/06-traffic-manager-control-flow.png)

读这张图时可以把蓝色箭头理解成同步主路径，把橙色虚线理解成异步回调或收尾动作；后文所有函数基本都能归到这条闭环里。

## 3. 初始化阶段

### 3.1 `DoInitialize()`

`DoInitialize()` 是运行时对象图真正接上线的地方。

这里做了几件关键事：

1. 初始化 `m_dropAlphaPerPriority` 和 `m_evictAlphaPerPriority`。
2. 校验 `OnChipBuffer`、`OffChipBuffer`、策略对象和 `VOQManager` 都已注入。
3. 如果 `bmPolicy == THEMIS`，遍历所有 VOQ，把
   `ThemisVirtualOutputQueue::SetHeadBundleReadRequestCallback(...)`
   绑定到 `TrafficManager::RequestThemisHeadBundleRead()`。
4. 初始化每个 `OutputQueueManager` 和 scheduler。

从这里能看出一个重要边界：

- VOQ 不自己去触发 HBM readback。
- Themis VOQ 只在 head 是 DRAM 包时，通过 callback 把控制权交回 `TrafficManager`。

### 3.2 callback 接线

这一组 callback 很容易在纯文字里看散，先看接线关系：

![图 6-2：`TrafficManager` 的 callback 接线](figures/06-callback-wiring.png)

这张图的关键是区分“谁发起动作”和“谁把控制权交还给 `TrafficManager`”：SRAM 和 DRAM 读完都会汇合到 `ReadComplete()`，而 eviction、Themis readback 和端口 credit 又分别从不同模块回调回来。

在 `SetOffChipBuffer()` / `SetOnChipBuffer()` 一侧，`TrafficManager` 还会把几个关键 callback 接上：

- `OffChipBuffer::SetReadCompleteCallback(...)`
  -> `TrafficManager::ReadComplete`
- `OffChipBuffer::SetEvictCallback(...)`
  -> `TrafficManager::CheckEviction`
- `OffChipBuffer::SetThemisReadbackCompleteCallback(...)`
  -> `TrafficManager::OnThemisBundleReadComplete`
- `OnChipBuffer::SetReadCompleteCallback(...)`
  -> `TrafficManager::ReadComplete`
- `EvictionControl::SetDoEvictCallback(...)`
  -> `TrafficManager::DoEvict`
- `OutputQueueManager::SetSendCreditCallback(...)`
  -> `TrafficManager::CreditReceived`

这组 callback 基本就是运行时主线。

核心接线在源码里就是几行显式绑定：

```cpp
offChipBuffer->SetReadCompleteCallback(MakeCallback(&TrafficManager::ReadComplete, this));
offChipBuffer->SetEvictCallback(MakeCallback(&TrafficManager::CheckEviction, this));
offChipBuffer->SetThemisReadbackCompleteCallback(
    MakeCallback(&TrafficManager::OnThemisBundleReadComplete, this));
onChipBuffer->SetReadCompleteCallback(MakeCallback(&TrafficManager::ReadComplete, this));
```

这段代码直接说明：

- SRAM 和 DRAM 最终都汇合到 `ReadComplete()`。
- off-chip 路径在资源释放后会反向触发一次 `CheckEviction()`。
- Themis 的 bundle 读回走的是单独的 bundle 级 callback。

## 4. 入包路径

### 4.1 `CheckAdmission()`

`CheckAdmission(item)` 本身很薄，只做一件事：

1. 调用 `m_admissionControl->CheckAdmission(item)`。
2. 把返回结果交给 `PacketAdmissionChecked(item, decision)`。

因此，真正的入口逻辑不在 `CheckAdmission()`，而在 `PacketAdmissionChecked()`。

这一层在源码里非常薄：

```cpp
AdmissionControl::AdmissionDecision decision = m_admissionControl->CheckAdmission(item);
PacketAdmissionChecked(item, decision);
```

也就是说，policy 只回答“该怎么处理”，真正的落地动作都在 `PacketAdmissionChecked()`。

### 4.2 `PacketAdmissionChecked()`

这是入队主路径最关键的函数。

它先读出：

- `port = item->GetPacket()->GetTmDstPort()`
- `tc = item->GetPacket()->GetTmTrafficClass()`
- `voqId = MapVOQId(port, tc)`

然后根据 `AdmissionDecision.result` 分三类处理：

- `ENQUEUE_SRAM`
- `ENQUEUE_DRAM`
- `DROP`

函数一开始就把后续收尾所需的 key 抽了出来：

```cpp
uint32_t port = item->GetPacket()->GetTmDstPort();
uint32_t tc = item->GetPacket()->GetTmTrafficClass();
uint32_t voqId = MapVOQId(port, tc);
```

后面无论是入 SRAM、入 DRAM 还是 drop，本质上都是围绕这个 `voqId` 展开。

#### 普通 `ENQUEUE_SRAM`

普通路径会：

1. 如果不是 Themis，先 `m_voqManager->SetDramBundle(voqId, nullptr)`，关闭旧 bundle。
2. `m_onChipBuffer->Write(item)`。
3. `m_voqManager->Enqueue(item, voqId)`。
4. `PacketEnqueued(item)`。

对应源码就是：

```cpp
if (m_config.bmPolicy != TrafficManagerConfig::BufferManagerPolicy::THEMIS) {
    m_voqManager->SetDramBundle(voqId, nullptr);
}

m_onChipBuffer->Write(item);
m_voqManager->Enqueue(item, voqId);
PacketEnqueued(item);
```

这里能直接看出：普通 SRAM 入队时，`TrafficManager` 会先清掉旧 DRAM bundle 语境，再把 item 交给 SRAM 和 VOQ。

#### 普通 `ENQUEUE_DRAM`

普通 DRAM 路径会：

1. 计算 `wcacheChunckSize`、`dramBufferSize`、`maxChunckNum`。
2. 取当前 VOQ 绑定的 `DramBundle`。
3. 如果 bundle 不存在或放不下，重新 `AllocDramBundle()`。
4. 给 packet 设置：
   - `DramBundleId`
   - `DramBundleOffset`
5. `bundle->AddOneItem(...)`
6. `voq->AttachDramBundle(bundle)`
7. `m_offChipBuffer->MapChannelId(bundle)`
8. `m_offChipBuffer->Write(item)`
9. `m_voqManager->Enqueue(item, voqId)`
10. `PacketEnqueued(item)`

这说明 DRAM 路径的关键不在于“包直接进内存”，而在于“先归入一个 bundle，再下发异步写请求”。

最关键的几行是：

```cpp
item->GetPacket()->SetDramBundleId(dramBundleId);
item->GetPacket()->SetDramBundleOffset(offset);
bundle->AddOneItem(item, wcacheChunckSize, wcacheChunckOccupy);
voq->AttachDramBundle(bundle);
m_offChipBuffer->MapChannelId(bundle);
m_offChipBuffer->Write(item);
```

顺序不能乱，因为 `Write()` 依赖前面已经写好的 bundle id、offset 和 channel 映射。

#### `DROP`

drop 路径会：

1. `m_voqManager->DropBeforeEnqueue(item, voqId)`
2. `PacketDropped(item, dropClass)`

其中真正更新全局 drop 统计的是 `PacketDropped()`。

### 4.3 Themis 的 admission 特例

`PacketAdmissionChecked()` 对 Themis 单独做了两组修正：

- `ENQUEUE_DRAM` 前先检查 open bundle、WCache 和 free dram buffer。
- `ENQUEUE_SRAM` 前先调用 `SelectThemisOverflowVictims({item})`，必要时优先丢 resident victim 或 incoming item。

这说明 Themis 的 admission 不只是“检查资源够不够”，还会在入队时主动做 rank-aware 的 overflow 处理。

## 5. `PacketEnqueued()`：入队后的公共收尾

所有真正成功入队的包都会经过 `PacketEnqueued()`。

这个函数做了四件事：

1. 按 packet `Location` 更新全局 SRAM/DRAM buffered 统计。
2. 触发 `m_tracePacketEnqueued`。
3. 如果是 Themis 且包在 SRAM，调用 `InsertThemisSramItem(item)` 把它加入 rank 索引。
4. 找到目标端口的 `OutputQueueManager`，调用 `CreditRequest()`。
5. 最后调用 `CheckEviction()`。

这个顺序说明两个重要事实：

- enqueue 完成后，系统会立刻尝试拿 credit 发包。
- enqueue 完成后，也会立刻重新评估是否该驱逐。

源码中的收尾也正是这样排的：

```cpp
Ptr<OutputQueueManager> oq_manager = GetOQManager(port);
oq_manager->CreditRequest();
CheckEviction();
```

## 6. 出队路径

### 6.1 `CreditReceived(port, credit)`

端口有 credit 时，`TrafficManager` 会：

1. 如果是 Themis 且端口被 block，直接返回。
2. 拿到该端口的 credit scheduler。
3. 调用 `scheduler->Schedule(credit, items)`。
4. 如果成功拿到一批 item，则调用 `PacketDequeued(items)`。

因此，`TrafficManager` 不自己遍历 VOQ 选包，而是把“选谁”交给 scheduler。

核心代码就是：

```cpp
Ptr<ScheduleNode> scheduler = GetCreditScheduler(port);
bool ok = scheduler->Schedule(credit, items);
if (ok && !items.empty()) {
    PacketDequeued(items);
}
```

### 6.2 `PacketDequeued(items)`

`PacketDequeued()` 是 dequeue 后真正的动作收尾。

对每个 item，它会：

1. 根据 `Location` 判断来自 SRAM 还是 DRAM。
2. 更新全局 SRAM/DRAM buffered 统计。
3. 若是 Themis SRAM item，则 `RemoveThemisSramItem(item)`。
4. 若是 Themis DRAM item，则在第一次遇到 bundle 时：
   - 找出对应 `DramBundle`
   - `RemoveThemisHbmBundle(bundle)`
   - 如有必要清掉 `m_themisOpenDramBundle`
5. 把 item 送进目标端口的 `OutputQueueManager::Enqueue(item)`。
6. 记录 `SetTmReadComplete(false)` 和 `SetReadStart(Simulator::Now())`。
7. 如果来源是 SRAM，就 `m_onChipBuffer->Read(item)`；否则 `m_offChipBuffer->Read(item)`。

注意这里的顺序是：

- 先进入端口 queue disc。
- 再异步读取底层 buffer。

也就是说，端口 queue disc 承担的是“等待真实数据回来之前的发送路径承接”，而不是替代底层 buffer。

这一点在源码顺序里非常清楚：

```cpp
oq_manager->Enqueue(item);

if (!dequeue_dram) {
    m_onChipBuffer->Read(item);
} else {
    m_offChipBuffer->Read(item);
}
```

先进入端口 queue disc，再触发 SRAM/DRAM 读回。

## 7. `ReadComplete()`：异步读完成

无论读来自 SRAM 还是 DRAM，最终都会走到 `ReadComplete(item)`。

这个函数做了：

1. 校验 `ReadStart` 已经设置。
2. 记录 `ReadEnd = Simulator::Now()`。
3. 断言 `TmReadComplete` 之前还没被置位。
4. `SetTmReadComplete(true)`。
5. `SetLocation(Packet::Location::NOTINBUFFER)`。
6. 触发 `m_tracePacketReadLatency`。
7. 找到对应端口的 `OutputQueueManager`，调用 `Run()`。
8. 如果是 Themis，再调用 `CheckEviction()`。

这说明真正触发端口继续发包的是 `ReadComplete()` 里的 `oq_manager->Run()`。

最关键的三句是：

```cpp
item->GetPacket()->SetTmReadComplete(true);
item->GetPacket()->SetLocation(Packet::Location::NOTINBUFFER);
oq_manager->Run();
```

读完成之后，packet 的语义已经从“仍驻留在 buffer 中”切换成“已经可由端口继续发送”。

## 8. 驱逐路径

### 8.1 `CheckEviction()`

`CheckEviction()` 不直接驱逐，只做一件事：

- 如果当前 `bufferModel != SRAM_ONLY`，就 `ScheduleNow(&EvictionControl::CheckEviction, ...)`

也就是说：

- 是否需要驱逐，由 `EvictionControl` 决定。
- 真正执行驱逐，由 callback 重新回到 `TrafficManager::DoEvict()`。

对应代码就是：

```cpp
if (m_config.bufferModel != TrafficManagerConfig::BufferModel::SRAM_ONLY) {
    Simulator::ScheduleNow(&EvictionControl::CheckEviction, m_evictionControl);
}
```

### 8.2 `DoEvict()`

普通路径下：

1. 计算 `maxChunckNum = dramBufferSize / wcacheChunckSize`。
2. 调用 evict scheduler 的 `Schedule(wcacheChunckSize, maxChunckNum, items)`。
3. 如果拿到 items，就调用 `PacketEvicted(items)`。

Themis 路径下，`DoEvict()` 直接分叉：

- `ShouldStartThemisSwapOut()`
  -> `StartThemisSwapOut()`
- `ShouldStartThemisSwapIn()`
  -> `StartThemisSwapIn()`

### 8.3 `PacketEvicted(items)`

普通 eviction 实现会：

1. `AllocDramBundle()`。
2. 为每个 item 设置：
   - `DramBundleId`
   - `DramBundleOffset`
3. `bundle->AddOneItem(...)`
4. `MapChannelId(bundle)`
5. 更新全局 SRAM/DRAM 统计。
6. `m_onChipBuffer->Read(item, false)` 释放 SRAM 占用，但不发端口。
7. `m_offChipBuffer->Write(item)` 把 item 写入 DRAM。
8. 触发 `m_tracePacketEvicted`。

这一条路径说明：eviction 不是 dequeue，而是“驻留位置从 SRAM 迁到 DRAM”。

最直接的证据是：

```cpp
m_onChipBuffer->Read(item, false);
m_offChipBuffer->Write(item);
```

这里 `Read(..., false)` 释放的是 SRAM 占用，不会把 item 送到端口。

## 9. Themis 扩展点

`TrafficManager` 里专门有一组 Themis 状态：

- `m_themisSramIndex`
- `m_themisHbmIndex`
- `m_themisOpenDramBundle`
- `m_themisReadbackBundles`
- `m_themisPortBlockState`

从代码结构看，Themis 的特殊之处在于：

- SRAM resident item 有一个额外的 rank 索引。
- HBM bundle 也有一个 rank 索引。
- 当 head item 在 DRAM 时，VOQ 不直接 dequeue，而是请求 bundle readback。

因此，Themis 的复杂性主要不在 VOQ，而在 `TrafficManager` 里扩展出的这一套状态机。
