# 9. 入队到出队的完整执行路径

前面几章是分模块看，这一章把完整链路串起来：新包进入 `QueueDisc` 后，如何变成一个带 rank 的逻辑项，如何在需要时经历 HBM 异步读，最后怎样真正交给链路。

## 1. 入队路径：`DoEnqueue -> doenqueue -> AcceptPacket`

`QueueDisc` 的入口是：

```cpp
bool SBM_BBQ2::DoEnqueue(Ptr<QueueDiscItem> item)
{
  int flowid = GetFlowId(item);
  if (flowid == 1e9) {
    DropBeforeEnqueue(item, "QueueLimit");
    return false;
  }
  m_scheduler.doenqueue(Pkt(item, flowid), m_linkRate);
  return true;
}
```

真正的逻辑发生在 `doenqueue()`：

```cpp
void SBM_BBQ2::PifoTreeScheduler::doenqueue(const Pkt &pkt,DataRate LinkRate)
{
  int fid = pkt.flowid;
  if (treepath.find(fid) == treepath.end()){
    return;
  }

  const auto &path = treepath[fid];
  std::vector<double> ranks;
  for (int pid : path) {
    ranks.push_back(rank_cal(pkt, fid, pid,LinkRate));
  }

  double finalRank = ranks.back();

  fid2pktid[fid] = fid2pktid[fid]+1;
  int pktid = fid2pktid[fid];
  FidPid fidpid = MakeFidPid(static_cast<Fid>(fid), static_cast<Seq>(pktid));

  m_buffer->AcceptPacket(pkt.pktItem, fidpid,finalRank);
  auto pktPtr = std::make_shared<Pkt>(pkt);
  PIFO::PifoItem finalItem(finalRank, pktPtr, fid, pktid, path.back());
  pifo_map[path.back()].pifo_queue.push(finalItem);
}
```

这段代码非常关键，因为它把一个真实数据包拆成两个并行视图：

- **缓存视图**
  `AcceptPacket(pkt, fidpid, finalRank)`
- **调度视图**
  `PIFO::PifoItem(finalRank, pktPtr, fid, pktid, ...)`

所以系统里从这里开始同时存在：

- 一个“真实包驻留在哪里”的问题
- 一个“逻辑上谁该先发”的问题

## 2. root PIFO 出队时会先跳过陈旧项

`dodequeue()` 的开头不是直接取一个 `top()` 就返回，而是循环清理失效项：

```cpp
while (!rootQ.pifo_queue.empty()) {
  const auto& topItem = rootQ.pifo_queue.top();
  result = topItem.pkt;
  fid = topItem.flowid;
  pktid = topItem.pktid;
  fidpid = MakeFidPid(static_cast<Fid>(fid), static_cast<Seq>(pktid));
  if (m_buffer->IsPacketInBuffer(fidpid)) {
    rootQ.pifo_queue.pop();
    found = true;
    break;
  } else {
    if (m_buffer->m_packetState.find(fidpid) == m_buffer->m_packetState.end()) {
      DropNum++;
    }
    rootQ.pifo_queue.pop();
    if(rootQ.pifo_queue.empty()){
      return Pkt(nullptr, -1);
    }
  }
}
```

这里要特别注意：

- PIFO 队列中可能留着已经被 drop 或迁移清理掉的旧项
- `IsPacketInBuffer(fidpid)` 是最终仲裁条件

也就是说，PIFO 并不是唯一真相；最终真相在缓冲器状态里。

## 3. 若最小 rank 包在 SRAM，出队很直接

```cpp
if (m_buffer->IsPacketInHBM(fidpid)) {
  ...
} else {
  m_buffer->PopFromWorking(fidpid);
  dequeuefromSRAM++;
}
```

SRAM 命中路径只做两件事：

- 从工作集合中删除这个包
- 统计一次 SRAM 命中

这就是最理想的 fast path。

## 4. 若最小 rank 包在 HBM，出队会被拆成两个阶段

HBM 路径的代码更复杂：

```cpp
if (m_buffer->IsPacketInHBM(fidpid)) {
  if (m_buffer->m_sramUsedBytes > pullThreshold * TOTAL_SRAM_BYTES
      && m_buffer->isMovingBatchNum < 3) {
    m_buffer->isMovingBatchNum++;
    m_buffer->MoveBatchToHbm();
  }

  m_parent->isDequeueing = true;
  latency = m_buffer->CalculateDelay(m_buffer->pkt2blocks[fidpid], 0, Simulator::Now().GetSeconds());

  auto st = m_buffer->m_packetState.find(fidpid);
  if (st != m_buffer->m_packetState.end()) {
    st->second.ispacketMoving = 1;
  }

  auto hit = m_buffer->hbmIter.find(fidpid);
  if (hit != m_buffer->hbmIter.end()) {
    m_buffer->HbmIndex.erase(hit->second);
    m_buffer->hbmIter.erase(hit);
    m_buffer->UpdateAdmissionThreshold();
  }

  Simulator::Schedule(Seconds(latency), &SBM_buffer_BBQ2::FreeHBMBlocks, m_buffer, fidpid);
  Simulator::Schedule(Seconds(latency), &SBM_BBQ2::UnlockDequeue, m_parent, fidpid);
  m_parent->lastHBMpkt = result->pktItem;
  return Pkt(nullptr, -1);
}
```

这一段可以拆成五个动作：

1. 如果 SRAM 仍偏满，先顺手做一次 swap-out
2. `isDequeueing = true`
   把整个 `QueueDisc` 锁住，避免链路在 HBM 读完成前继续要包
3. 计算这个包对应 block 的 HBM 读延迟
4. 把这个包从 `HbmIndex` 中摘掉，更新 admission threshold
5. 调度两个异步回调：
   - `FreeHBMBlocks`
   - `UnlockDequeue`

然后本次 `dodequeue()` 返回空。

### 4.1 这里不是“直接从 HBM 把包同步拿出来”

这段逻辑的关键点是：`BBQ2` 不会在当前这次 `dodequeue()` 里同步把 HBM 包返回给链路，而是把它改写成一次**异步服务过程**。触发顺序是：

1. root PIFO 先在逻辑上选中这个包
2. `dodequeue()` 发现它在 HBM，于是把整个 `QueueDisc` 置成 `isDequeueing = true`
3. 根据 `pkt2blocks[fidpid]` 计算这次 HBM 读的访问延迟
4. 立刻把该包从 `HbmIndex` 中摘掉，避免它在读完成前再次参与：
   - admission threshold 计算
   - `PullRowFromHbm()` 的 seed 选择
5. 把真实 `QueueDiscItem` 暂存在 `lastHBMpkt`
6. 当前这次 `DoDequeue()` 返回空，链路这一拍拿不到包
7. 等延迟结束后，再通过回调释放 block、解锁出队
8. 下一次 `DoDequeue()` 才真正把这个包交给链路

所以如果一句话概括，“调度出队的包在 HBM” 在本仓库里并不是立刻出队，而是被建模成一次会阻塞后续出队的 HBM 读事务。

### 4.2 为什么要把 `ispacketMoving` 置 1，并把它从 `HbmIndex` 里删掉

源码里这两步连在一起：

```cpp
auto st = m_buffer->m_packetState.find(fidpid);
if (st != m_buffer->m_packetState.end()) {
  st->second.ispacketMoving = 1;
}

auto hit = m_buffer->hbmIter.find(fidpid);
if (hit != m_buffer->hbmIter.end()) {
  m_buffer->HbmIndex.erase(hit->second);
  m_buffer->hbmIter.erase(hit);
  m_buffer->UpdateAdmissionThreshold();
}
```

这表示该包一旦开始“服务中的 HBM 读”，就会从普通 HBM 驻留集合中临时摘除：

- `ispacketMoving = 1`
  防止它被 `MoveBatchToHbm()`、`PullRowFromHbm()` 等迁移逻辑再次选中
- 从 `HbmIndex` 删除
  防止它继续充当当前 off-chip min rank，影响 admission threshold

因此，HBM 队首包在服务期间是一个单独的中间态：它还没真正离开系统，但也不再算作可参与重平衡或阈值计算的普通 HBM 驻留包。

### 4.3 `PacketQueue.erase()` 在这里更像防御性清理

HBM 出队路径里还有这段代码：

```cpp
for (auto it = m_buffer->PacketQueue.begin(); it != m_buffer->PacketQueue.end(); ++it) {
  auto tempfidpid = std::get<0>(*it);
  if (tempfidpid == fidpid) {
    m_buffer->PacketQueue.erase(it);
    break;
  }
}
```

按主路径语义，`location == 1` 的 HBM 包在 `CompleteMoveBatchToHBM()` 后通常已经不在 `PacketQueue` 里，所以这里大多数时候删不到任何东西。更合理的理解是：

- 这不是 HBM 包的主要摘除动作
- 它更像一个防御性清理，避免队列里残留同一个 `fidpid` 的 SRAM 索引项

真正决定“这个包是否还在系统里”的仍然是 `m_packetState`，而不是 `PacketQueue`。

## 5. `DoDequeue()` 如何把异步结果交回链路

```cpp
Ptr<QueueDiscItem> SBM_BBQ2::DoDequeue(void)
{
  if(isDequeueing){
    return nullptr;
  }
  if(lastHBMpkt!=nullptr){
    Ptr<QueueDiscItem> item = lastHBMpkt;
    lastHBMpkt = nullptr;
    m_lastExitTime = Simulator::Now()+delay;
    return item;
  }

  Pkt pkt = m_scheduler.dodequeue(m_linkRate);
  if(pkt.pktItem != nullptr) m_lastExitTime = Simulator::Now()+delay;
  return pkt.pktItem;
}
```

这里的机制是：

- 如果 HBM 读还没完成：`isDequeueing == true`，直接返回空
- 如果 HBM 读已经完成：`lastHBMpkt != nullptr`，把缓存好的包交出去
- 否则走普通调度路径

因此 HBM 出队并不是同步阻塞，而是：

- 第一次调用：开始服务，返回空
- 延迟结束后：下一次 `DoDequeue()` 真正返回包

### 5.1 这实际上模拟了 head-of-line blocking

`DoDequeue()` 先检查的是全局布尔量：

```cpp
if(isDequeueing){
  return nullptr;
}
```

这意味着当前实现不是“某个 flow 被 HBM miss 阻塞”，而是**整个 `QueueDisc` 的出队口**在等待这次 HBM 读完成。只要 `isDequeueing` 还没清零，后续所有 dequeue 调用都会直接返回空。

因此这里建模的是一个更强的 HOL 语义：

- root PIFO 已经选中了一个逻辑最小 rank 包
- 但这个包在 HBM
- 那么整个出队口暂停，直到这次 HBM 读结束

这也是为什么 `lastHBMpkt` 只是暂存一个包，而不是一个队列。

## 6. `UnlockDequeue()` 完成最后的状态清理

```cpp
void SBM_BBQ2::UnlockDequeue(FidPid fidpid)
{
  auto* buf = m_scheduler.m_buffer;
  auto it = buf->m_packetState.find(fidpid);
  if (it != buf->m_packetState.end()) {
    buf->m_packetState.erase(it);
  }
  isDequeueing = false;
}
```

这说明对于“从 HBM 直接出队”的包来说，最终删除状态的动作不是在 `dodequeue()` 里完成的，而是在延迟回调里做。

所以这份实现的 end-to-end 语义应该描述成：

- PIFO 先选择逻辑上最小 rank 包
- 如果它在 HBM，就把这个逻辑出队拆成一个异步服务过程
- 服务完成后再真正把包交给链路并删掉状态

### 6.1 `FreeHBMBlocks()` 和 `UnlockDequeue()` 分工不同

延迟结束后会同时调度两个回调：

```cpp
Simulator::Schedule(Seconds(latency), &SBM_buffer_BBQ2::FreeHBMBlocks, m_buffer, fidpid);
Simulator::Schedule(Seconds(latency),
                &SBM_BBQ2::UnlockDequeue,
                m_parent,fidpid);
```

它们的职责并不一样：

- `FreeHBMBlocks(fidpid)`
  释放 `pkt2blocks[fidpid]` 对应的 HBM block，删除 `row2packets` 索引，并把 `location` 从 `1` 改成 `0`
- `UnlockDequeue(fidpid)`
  真正把 `m_packetState[fidpid]` 删除，并把 `isDequeueing` 置回 `false`

对应源码是：

```cpp
void SBM_buffer_BBQ2::FreeHBMBlocks(FidPid fidpid) {
  RemoveRowIndexForPacket(fidpid);
  std::vector<BlockLocation> locs = pkt2blocks[fidpid];
  for (const auto &loc : locs) {
    m_hbm[loc.pc][loc.bg][loc.bank][loc.row][loc.col] = false;
  }
  pkt2blocks.erase(fidpid);

  if (m_packetState.find(fidpid) != m_packetState.end()) {
    if(m_packetState[fidpid].location == 1) {
      m_packetState[fidpid].location = 0;
    }
  }
  ...
}
```

```cpp
void SBM_BBQ2::UnlockDequeue(FidPid fidpid)
{
  auto* buf = m_scheduler.m_buffer;
  auto it = buf->m_packetState.find(fidpid);
  if (it != buf->m_packetState.end()) {
    buf->m_packetState.erase(it);
  }
  isDequeueing = false;
}
```

所以“HBM 包出队完成”并不是单个函数一次做完，而是两个并列回调共同完成：

- buffer 侧释放物理占用
- queue-disc 侧恢复逻辑出队

## 7. 哪些地方只是“统计丢包”，并不是真正执行 drop

源码里有几处很容易误判。

### 7.1 `dodequeue()` 中的 `DropNum++` 不是丢包现场

```cpp
if (m_buffer->m_packetState.find(fidpid) == m_buffer->m_packetState.end())
{
  DropNum++;
}
```

这里发生的事情是：

- root PIFO 顶部还有一个旧的 `PifoItem`
- 但对应的真实包已经在更早的某个地方被删掉了

所以这里是在**给失效的 PIFO 项记一次丢包统计**，不是当前这行代码又把包丢了一次。

### 7.2 `DoEnqueue()` 里的 `DropBeforeEnqueue` 看起来像丢包点，但目前几乎不可达

```cpp
int flowid = GetFlowId(item);
if (flowid == 1e9) {
  DropBeforeEnqueue(item, "QueueLimit");
  return false;
}
```

但当前 `GetFlowId()` 的失败返回值是 `65534`，不是 `1e9`。所以在这份代码现状下：

- 这条分支像是遗留保护逻辑
- 不是 `BBQ2` 主路径上现实会命中的主要丢包点

## 8. 归纳：`BBQ2` 主路径的真实丢包位置

如果只看 `BBQ2` 主路径，真实丢包点可以归纳成三类：

1. **正常容量淘汰**
   `DropPacket()`，从 SRAM 丢掉当前最大 rank 包
2. **HBM 直写批并发过多**
   `FlushHbmWriteBuffer()` 中整批丢掉 `m_hbmWriteBuffer`
3. **异常型失败路径**
   `MoveBatchToHbm()` 在 HBM block 分配失败后的回滚分支

其中最核心、最正常的一类仍然是第 1 类：`DropPacket()`。
