# 06. `TrafficManager` 总控实现

本章只围绕 `TrafficManager` 讲代码，不讨论外层 helper。

## 1. 主要源码文件

- `src/traffic-control/model/traffic-manager.h`
- `src/traffic-control/model/traffic-manager.cc`
- `src/traffic-control/model/virtual-output-queue-manager.h`
- `src/traffic-control/model/virtual-output-queue-manager.cc`
- `src/traffic-control/model/output-queue-manager.h`
- `src/traffic-control/model/output-queue-manager.cc`
- `src/traffic-control/model/on-chip-buffer.h`
- `src/traffic-control/model/off-chip-buffer.h`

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

```mermaid
flowchart LR
    IN[Ingress] --> CA[CheckAdmission]
    CA --> AC[AdmissionControl::CheckAdmission]
    AC --> PAC[PacketAdmissionChecked]
    PAC -->|ENQUEUE| PE[PacketEnqueued]
    PAC -->|DROP| PD[PacketDropped]
    PE --> CR[OutputQueueManager::CreditRequest]
    CR --> CRec[CreditReceived]
    CRec --> PDQ[PacketDequeued]
    PDQ --> Q[OutputQueueManager::Enqueue]
    PDQ --> SRC{buffer source}
    SRC -->|SRAM| SR[OnChipBuffer::Read]
    SRC -->|DRAM| DR[OffChipBuffer::Read]
    SR --> RC[ReadComplete]
    DR --> RC
    RC --> RUN[OutputQueueManager::Run]
    PE --> CE[CheckEviction]
    DR -->|WCache release callback| CE
    RC -.->|THEMIS only| CE
    CE --> EC[EvictionControl::CheckEviction]
    EC --> DE[DoEvict]
    DE --> EV[PacketEvicted / Themis migration]
```

`ReadComplete()` 到 `CheckEviction()` 的虚线只适用于 Themis；普通 SRAM/DRAM dequeue read
完成时不会从 `ReadComplete()` 再触发 eviction check。普通 off-chip 路径还会在 WCache chunk
释放后通过 callback 回到 `CheckEviction()`。

## 3. 初始化阶段

### 3.1 `DoInitialize()`

`DoInitialize()` 是运行时对象图真正接上线的地方。

这里做了几件关键事：

1. 初始化 `m_dropAlphaPerPriority` 和 `m_evictAlphaPerPriority`。
2. 校验 `OnChipBuffer`、策略对象和 `VOQManager` 都已注入；只有当前配置
   `UsesOffChipBuffer()` 时才要求 `OffChipBuffer` 非空。
3. 如果 `bmPolicy == THEMIS`，遍历所有 VOQ，把
   `ThemisVirtualOutputQueue::SetHeadBundleReadRequestCallback(...)`
   绑定到 `TrafficManager::RequestThemisHeadBundleRead()`。
4. 初始化每个 `OutputQueueManager` 和 scheduler；存在 off-chip buffer 时还断言每个端口的
   `CreditSize >= DramBufferSize`。

从这里能看出一个重要边界：

- VOQ 不自己去触发 HBM readback。
- Themis VOQ 只在 head 是 DRAM 包时，通过 callback 把控制权交回 `TrafficManager`。

### 3.2 callback 接线

这一组 callback 很容易在纯文字里看散，先看接线关系：

```mermaid
flowchart LR
    OCB[OnChipBuffer] -->|SetReadCompleteCallback| RC[TrafficManager::ReadComplete]
    OCB2[OffChipBuffer] -->|SetReadCompleteCallback| RC
    OCB2 -->|SetEvictCallback| CE[TrafficManager::CheckEviction]
    OCB2 -->|SetThemisReadbackCompleteCallback| TR[TrafficManager::OnThemisBundleReadComplete]
    EC[EvictionControl] -->|SetEvictCallback| DE[TrafficManager::DoEvict]
    OQM[OutputQueueManager] -->|SetSendCreditCallback| CR[TrafficManager::CreditReceived]
    TVQ[ThemisVirtualOutputQueue] -->|SetHeadBundleReadRequestCallback| HR[TrafficManager::RequestThemisHeadBundleRead]
```

这里要区分“谁发起动作”和“谁把控制权交还给 `TrafficManager`”：SRAM 和普通 DRAM 读完
都会汇合到 `ReadComplete()`，而 eviction、Themis readback 和端口 credit 又分别从不同
模块回调回来。

在各 setter 中，`TrafficManager` 还会把几个关键 callback 接上：

- `OffChipBuffer::SetReadCompleteCallback(...)`
  -> `TrafficManager::ReadComplete`
- `OffChipBuffer::SetEvictCallback(...)`
  -> `TrafficManager::CheckEviction`
- `OffChipBuffer::SetThemisReadbackCompleteCallback(...)`
  -> `TrafficManager::OnThemisBundleReadComplete`
- `OnChipBuffer::SetReadCompleteCallback(...)`
  -> `TrafficManager::ReadComplete`
- `EvictionControl::SetEvictCallback(...)`
  -> `TrafficManager::DoEvict`
- `OutputQueueManager::SetSendCreditCallback(...)`
  -> `TrafficManager::CreditReceived`

实际 setter 名称是 `EvictionControl::SetEvictCallback()`。`SetEvictionControl()` 在保存对象
后立即安装这个 callback；`AddOQManager()` 才会安装 send-credit callback 和
`EgressBufferUsage` trace。批量 `SetOQManager()` 只替换 vector，不执行这些逐对象接线。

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

另两条接线发生在对应 setter 中：

```cpp
m_evictionControl = evictionControl;
m_evictionControl->SetEvictCallback(MakeCallback(&TrafficManager::DoEvict, this));

oqManager->SetSendCreditCallback(MakeCallback(&TrafficManager::CreditReceived, this));
oqManager->TraceConnectWithoutContext(
    "EgressBufferUsage",
    MakeCallback(&TrafficManager::EgressBufferUsage, this));
```

## 4. 入包路径

### 4.1 `CheckAdmission()`

`CheckAdmission(item)` 是外部入包边界。它先把每个到达包计入
`nTotalArrivedPackets/nTotalArrivedBytes`，再做 admission；因此即使 policy 最终 drop，
arrival 统计也不会丢失。

之后它再做两件事：

1. 调用 `m_admissionControl->CheckAdmission(item)`。
2. 把返回结果交给 `PacketAdmissionChecked(item, decision)`。

因此，真正的入口逻辑不在 `CheckAdmission()`，而在 `PacketAdmissionChecked()`。

这一层在源码里非常薄：

```cpp
m_stats.nTotalArrivedPackets += 1;
m_stats.nTotalArrivedBytes += item->GetSize();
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

新建普通 bundle 时，代码还把 bundle rank 初始化为该 item 的 rank；启用 bandwidth-aware
WCache policy 时，`PacketEvicted()` 还会为后续 eviction item 计算并写入 rank。普通
`ENQUEUE_DRAM` 不会把 packet 重新写入 `m_voqManager->SetDramBundle()`，而是通过
`voq->AttachDramBundle(bundle)` 更新该 VOQ 的最近 bundle 指针。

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

Themis 的 DRAM admission 在 `ThemisVariant::PORTWISE` 下按目标端口维护 open bundle；
`LEGACY` 使用全局 `m_themisOpenDramBundle`。两种变体都会在空间不足时分配新 bundle；
如果复用中的新包 rank 更小，则从 HBM rank index 移除旧 bundle、更新 bundle rank 后重新
插回。包加入 bundle 后会 `MapChannelId()`、`OffChipBuffer::Write()`、VOQ enqueue；bundle
达到一个 DRAM buffer 容量时清空对应的 open 指针。WCache 不足或需要新 bundle 但 bundle
pool 用尽时，decision 会被改成 `DROP(DRAM)`。

Themis 的 SRAM admission 先按 rank 比较 incoming item 与 resident SRAM items，删除选中的
resident victim；如果必须丢 incoming item，则在 VOQ 入队前走 `DropBeforeEnqueue()` 和
`PacketDropped(SRAM)`。这条分支会自行发 arrival trace 并提前返回，不能再按普通分支重复
trace。

这说明 Themis 的 admission 不只是“检查资源够不够”，还会在入队时主动做 rank-aware 的 overflow 处理。

## 5. `PacketEnqueued()`：入队后的公共收尾

所有真正成功入队的包都会经过 `PacketEnqueued()`。

这个函数按以下顺序完成五件事：

1. 按 packet `Location` 更新全局 SRAM/DRAM buffered 统计。
2. 触发 `m_tracePacketEnqueued`。
3. 如果是 Themis 且包在 SRAM，调用 `InsertThemisSramItem(item)` 把它加入 rank 索引。
4. 找到目标端口的 `OutputQueueManager`，调用 `CreditRequest()`。
5. 最后调用 `CheckEviction()`。

这个顺序说明两个重要事实：

- enqueue 完成后，系统同步调用一次 `CreditRequest()`；如果端口有空间，它会马上进入
  `CreditReceived()`。
- 最后的 `CheckEviction()` 只用 `ScheduleNow()` 把检查交给 `EvictionControl`，不会在
  `PacketEnqueued()` 内直接搬包。

源码中的收尾也正是这样排的：

```cpp
Ptr<OutputQueueManager> oq_manager = GetOQManager(port);
oq_manager->CreditRequest();
CheckEviction();
```

## 6. 出队路径

### 6.1 `CreditReceived(port, credit)`

端口有 credit 时，`TrafficManager` 会：

1. 如果是 Themis 且端口被 block，直接返回，引用参数 `credit` 不被消费。
2. 拿到该端口的 credit scheduler。
3. 调用 `scheduler->Schedule(credit, items)`。
4. 只有 `ok && !items.empty()` 时才调用 `PacketDequeued(items)`；Themis 的 head readback
   可能返回 `ok == true` 但 `items` 为空，用来表示端口已进入等待状态。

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
   - 如有必要清掉该 bundle 所属端口的 open 指针（LEGACY 为 `m_themisOpenDramBundle`，
     PORTWISE 为 `m_themisPortwiseStates[port].openBundle`）
5. 记录 `SetTmReadComplete(false)` 和 `SetReadStart(Simulator::Now())`。
6. 把 item 送进目标端口的 `OutputQueueManager::Enqueue(item)`。
7. 再按来源调用
   `m_onChipBuffer->Read(item)` 或 `m_offChipBuffer->Read(item)`。

注意这里的顺序是：

- 先进入端口 queue disc。
- 再异步读取底层 buffer。

也就是说，端口 queue disc 承担的是“等待真实数据回来之前的发送路径承接”，而不是替代底层 buffer。
queue disc 的队首在 `TmReadComplete == false` 时不会真正 dequeue；read callback 之后由
`ReadComplete()` 再次调用 `Run()`。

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

普通 SRAM read 和普通 DRAM dequeue read 最终都会走到 `ReadComplete(item)`；Themis bundle
readback 走 `OnThemisBundleReadComplete(bundle, items)`，不会逐 item 调用这里的 callback。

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
`OffChipBuffer::RequestDone()` 在调用本函数前已经清理普通 DRAM bundle 的 id、offset 和
WCache chunk 字段；SRAM read 则由 `OnChipBuffer::Read()` 清零 SRAM occupy。Themis readback
不经过这些清理步骤，而是在 bundle 级 callback 中重新写入 SRAM。

## 8. 驱逐路径

### 8.1 `CheckEviction()`

`CheckEviction()` 不直接驱逐，只做一件事：

- 如果当前 `bufferModel != SRAM_ONLY`，就 `ScheduleNow(&EvictionControl::CheckEviction, ...)`

因此 `DRAM_DIRECT` 也会发起 eviction check，但 DT/BBM 等 eviction policy 会在发现该模型
不是 `SRAM_EVICT_DRAM` 时返回 false；Themis 则把同一个入口用于 swap-out/swap-in migration。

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

1. Themis 以外、且配置为 `BANDWIDTH_AWARE`，或配置为 `DT + WcachePolicy::BANDWIDTH_AWARE`
   且模型为 `SRAM_EVICT_DRAM` 时，先走 `DoRankBasedPushout()`。
2. 其他普通路径计算 `maxChunckNum = dramBufferSize / wcacheChunckSize`，调用 evict
   scheduler 的 `Schedule(wcacheChunckSize, maxChunckNum, items)`。
3. scheduler 成功返回并填充 items 后，调用 `PacketEvicted(items)`。

rank-based pushout 只在有完整 DRAM bundle 和 WCache 空间时工作；它扫描处于 `CONGEST` 且
非 SRAM-only 的 VOQ，选择最小 candidate rank 的 VOQ，再以该 VOQ 的 `Evict()` 结果建立
一个带 rank 的 bundle。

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
8. 对每个 item 触发 `m_tracePacketEvicted`；整个 batch 完成后，对每个被触及的目标端口
   再次调用 `CreditRequest()`。

这一条路径说明：eviction 不是 dequeue，而是“驻留位置从 SRAM 迁到 DRAM”。

最直接的证据是：

```cpp
m_onChipBuffer->Read(item, false);
m_offChipBuffer->Write(item);
```

这里 `Read(..., false)` 释放的是 SRAM 占用，不会把 item 送到端口。
由于 `OnChipBuffer::Read(..., false)` 会先把 location 设为 `NOTINBUFFER`，随后
`OffChipBuffer::Write()` 才把同一 item 设为 `DRAM`；这个短暂状态不会触发端口 read-complete。

## 9. Themis 扩展点

`TrafficManager` 里专门有一组 Themis 状态：

- `m_themisSramIndex`
- `m_themisHbmIndex`
- `m_themisOpenDramBundle`
- `m_themisPortwiseStates`
- `m_themisPortwiseNextPort`
- `m_themisReadbackBundles`
- `m_themisPendingHeadItems`
- `m_themisPortBlocks`

从代码结构看，Themis 的特殊之处在于：

- SRAM resident item 有一个额外的 rank 索引。
- HBM bundle 也有一个 rank 索引。
- 当 head item 在 DRAM 时，VOQ 不直接 dequeue，而是请求 bundle readback。

`m_themisReadbackBundles` 是按 bundle id 管理的全局 inflight readback 上下文；其中记录
读回 reason、等待的端口和需要保护的队首 item。`m_themisPortBlocks` 是另一层按端口保存
的 block 状态：`CreditReceived()` 只检查端口是否被 block，不能把“全局 bundle 正在读回”
误读成“所有端口都被 block”。一个 bundle 可以有全局 readback context，同时只阻塞其
等待的端口。

### 9.1 Themis head readback

`RequestThemisHeadBundleRead(head)` 的实际步骤是：

1. 通过 packet 的 `DramBundleId` 查找 bundle。
2. 如果该 bundle 已在 readback，则把当前端口和 head 加入已有 context，并继续 block 端口。
3. 如果 head 属于 open bundle，先 seal open bundle；open bundle 不能直接读回。
4. `StartThemisBundleReadback()` 从 HBM index 移除 bundle，注册 off-chip readback bundle，
   并为 bundle 内每个 item 发起 `OffChipBuffer::Read()`。

读回完成时，`OffChipBuffer` 调用 `OnThemisBundleReadComplete()` 而不是普通
`ReadComplete()`。当前实现对 `HEAD_DEQUEUE_READBACK` 和 `LOW_WATERMARK_SWAP_IN` 都执行同一
套完成动作：根据 rank 选择 resident/incoming victim，幸存 item 通过
`voq->MoveItemToSram()`、清理 DRAM 元数据、`OnChipBuffer::Write()` 重新驻留 SRAM，并更新
全局统计和 SRAM index。之后解除 context 中的所有端口 block，并向等待端口和被触及端口
发送 `CreditRequest()`；下一个 credit 才会再次调度已经回到 SRAM 的队首。

这里的 `reason` 用于标记 readback 上下文，但当前完成函数没有按 reason 分出两套搬运逻辑。

### 9.2 swap-out / swap-in

`DoEvict()` 在 `ThemisVariant::LEGACY` 下使用全局 SRAM/HBM index：当 SRAM buffered bytes
超过总 SRAM 的 80% 且有完整 DRAM bundle/WCache 资源时启动 swap-out；当 SRAM buffered bytes
低于总 SRAM 的 50% 时寻找 HBM bundle 做 swap-in。open bundle 作为候选时会先 seal，再启动
readback。

`ThemisVariant::PORTWISE` 则为每个端口维护独立 index 和 open bundle，按
`m_themisPortwiseNextPort` round-robin：先尝试满足端口 swap-out alpha 的端口，再尝试
满足 swap-in alpha 的端口。两种变体的 readback 仍共享全局 `m_themisReadbackBundles`，
但 PORTWISE 会在读回完成后再次触发 `CheckEviction()`。

swap-out 本身会创建一个 bundle、把 selected SRAM items 插入 HBM index，逐个调用
`voq->MoveItemToDram()`、释放 SRAM、设置 `Location::DRAM` 并通过 `OffChipBuffer::Write()`
提交写请求；它不走普通 `VirtualOutputQueue::Evict()`。

因此，Themis 的复杂性主要不在 VOQ，而在 `TrafficManager` 里扩展出的这一套状态机。
