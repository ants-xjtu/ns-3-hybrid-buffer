# 7. Swap-Out：SRAM 太满时，把大 rank 包迁去 HBM

本章只解释 `MoveBatchToHbm()` 这一条路径。它是 Themis 在本仓库里的主动迁出逻辑。

## 1. 高水位之后，系统从 `PacketQueue` 尾部选包

先给出触发总结。当前 `BBQ2` 代码里，`MoveBatchToHbm()` 的触发点分成两类。

### 1.1 当前实际生效的 swap-out 触发点

#### 触发点 A：新包进入 SRAM 后达到 80% 高水位

```cpp
if (m_sramUsedBytes >= 0.8 * TOTAL_SRAM_BYTES && isMovingBatchNum < 3) {
  isMovingBatchNum++;
  MoveBatchToHbm();
}
```

这段在 `AcceptPacket()` 中，所以：

- 一个新包被 admission 到 SRAM
- SRAM 使用量达到或超过 80%
- 当前并发迁移批次数还不到 3

就会立刻触发一次 swap-out。

#### 触发点 B：`FreeHBMBlocks()` 结束时发现 SRAM 仍高于 80%

```cpp
if ((m_sramUsedBytes >= 0.8*TOTAL_SRAM_BYTES) && isMovingBatchNum < 3) {
  isMovingBatchNum++;
  MoveBatchToHbm();
}
```

也就是说，在 HBM 读/写完成回调释放 block 后，系统会再次检查当前 SRAM 是否还太满，如果太满就继续迁出。

#### 触发点 C：`CompletePullRow()` 回拉完后又把 SRAM 顶到 80%

```cpp
if (m_sramUsedBytes >= 0.8 * TOTAL_SRAM_BYTES && isMovingBatchNum < 3) {
  isMovingBatchNum++;
  MoveBatchToHbm();
}
```

这说明 swap-in 和 swap-out 是闭环的：一次回拉可能立即触发下一次迁出。

#### 触发点 D：HBM 队首包准备出队时，若 SRAM 仍高于 50%

在 `dodequeue()` 里还有一条额外触发：

```cpp
double pullThreshold = 0.5;

if (m_buffer->m_sramUsedBytes > pullThreshold * SBM_buffer_BBQ2::TOTAL_SRAM_BYTES
    && m_buffer->isMovingBatchNum < 3)
{
  m_buffer->isMovingBatchNum++;
  m_buffer->MoveBatchToHbm();
}
```

这条路径的语义是：

- 当前逻辑队首包在 HBM，链路准备为它付出 HBM 读延迟
- 如果此时 SRAM 其实还偏满
- 就先顺手做一轮迁出，把一批低优先级 SRAM 包送去 HBM

### 1.2 代码里写了但默认没启用的触发点

`SBM_BBQ2.cc` 里有一个后台纠偏函数：

```cpp
void SBM_BBQ2::TryBufferMove ()
{
  auto buf = m_scheduler.m_buffer;

  if (buf->m_sramMaxRank > buf->m_admissionRankThreshold &&
      buf->m_sramHigherThanHbmCount >= 30 &&
      buf->isMovingBatchNum < 3)
  {
    buf->isMovingBatchNum++;
    buf->MoveBatchToHbm();
  }
  Simulator::Schedule (delay, &SBM_BBQ2::TryBufferMove, this);
}
```

但 `InitializeParams()` 并没有调度它，所以在当前代码现状下：

- 它代表一种“后台周期纠偏”的设计意图
- 但不是当前默认运行路径里实际生效的 swap-out 触发器

最关键代码如下：

```cpp
void SBM_buffer_BBQ2::MoveBatchToHbm() {
  u_int32_t totalPacketSizes = 0;
  std::multiset<Data,PktComp> batchpackets;
  std::vector<BlockLocation> totalAllocatedBlocks;
  auto it = PacketQueue.rbegin();

  while (it != PacketQueue.rend()) {
    FidPid fidpid = std::get<0>(*it);
    uint32_t pktSize = std::get<1>(*it);
    if (m_packetState.find(fidpid) != m_packetState.end() &&
        m_packetState[fidpid].ispacketMoving == 1) {
      it++;
      continue;
    }

    if (totalPacketSizes + pktSize > m_batchSize) {
      break;
    }
    std::vector<BlockLocation> pktblocks = AllocateHBMBlocks(pktSize);
    ...
    pkt2blocks[fidpid] = pktblocks;
    IndexRowsForPacket(fidpid, pktblocks);
    batchpackets.insert(*it);
    totalPacketSizes += pktSize;
    m_packetState[fidpid].ispacketMoving = 1;
    ++it;
  }
  ...
}
```

逐行解释如下：

- `auto it = PacketQueue.rbegin()`
  从 rank 最大的一端开始扫描
- `if ... ispacketMoving == 1`
  已在迁移中的包不能重复选中
- `if (totalPacketSizes + pktSize > m_batchSize)`
  迁出批次按字节数控制，上限是 `m_batchSize = 16000`
- `AllocateHBMBlocks(pktSize)`
  先给候选包预分配 HBM block
- `IndexRowsForPacket(fidpid, pktblocks)`
  提前把这些 block 对应的 row 建到 `row2packets`
- `ispacketMoving = 1`
  这批包从现在开始被锁住，其他路径不能再碰

这正是论文里“挑 SRAM 中 rank 最大的一批包”的代码化版本。

## 2. `DropPacket()` 也是从尾部找最大 rank，但语义不同

```cpp
void SBM_buffer_BBQ2::DropPacket() {
  for (auto it = PacketQueue.rbegin(); it != PacketQueue.rend(); ++it) {
    FidPid fidpid = std::get<0>(*it);
    if (m_packetState.find(fidpid) != m_packetState.end() &&
        m_packetState[fidpid].location == 0 &&
        m_packetState[fidpid].ispacketMoving == 0) {
      m_sramUsedBytes -= std::get<1>(*it);
      m_packetState.erase(fidpid);
      pkt2blocks.erase(fidpid);
      PacketQueue.erase(std::next(it).base());
      break;
    }
  }
}
```

`DropPacket()` 和 `MoveBatchToHbm()` 都从尾部选 rank 最大包，但区别是：

- `DropPacket()`：容量硬保护，直接删包
- `MoveBatchToHbm()`：主动迁移，尽量保数据不丢

所以不能把 swap-out 理解成“就是换一种形式的 drop”；它的目标是把低优先级包转存到 HBM。

## 3. 写延迟完成后，包才真正离开 SRAM

`MoveBatchToHbm()` 前半段只是“挑包 + 分配 block + 标记 moving”，真正的状态切换发生在完成回调：

```cpp
void SBM_buffer_BBQ2::CompleteMoveBatchToHBM(std::multiset<Data,PktComp> batchpackets) {
  for (auto it = batchpackets.begin(); it != batchpackets.end(); ) {
    FidPid fidpid = std::get<0>(*it);
    uint32_t pktSize = std::get<1>(*it);
    double rank = std::get<2>(*it);

    if (m_packetState.find(fidpid) == m_packetState.end()) {
      it = batchpackets.erase(it);
      continue;
    }
    m_sramUsedBytes -= pktSize;
    m_packetState[fidpid].location = 1;
    auto it2 = HbmIndex.insert(Data{fidpid, pktSize, rank});
    hbmIter[fidpid] = it2;
    UpdateAdmissionThreshold();
    UpdateSramStats();
    auto fit = std::find_if(PacketQueue.begin(), PacketQueue.end(),
      [&](const Data& d){ return std::get<0>(d) == fidpid; });
    if (fit != PacketQueue.end()) {
      PacketQueue.erase(fit);
    }
    m_packetState[fidpid].ispacketMoving = 0;
    ++it;
  }
  isMovingBatchNum --;
}
```

这段代码说明：

- 直到写完成前，包仍算“还在 SRAM”
- 写完成后才：
  - 扣减 `m_sramUsedBytes`
  - `location = 1`
  - 插入 `HbmIndex`
  - 从 `PacketQueue` 删除

所以迁移过程是一个显式的异步状态机，而不是瞬间切换。

## 4. 失败路径值得单独注意

`AllocateHBMBlocks(pktSize)` 失败时，代码会：

```cpp
if(pktblocks.empty()) {
  Simulator::Stop();
  if(!flag){
    isMovingBatchNum--;
    flag = true;
  }
}
```

后面还会走一个清理分支，把已经预选的包状态回滚。这说明：

- 这份实现默认认为 swap-out 过程中 block 分配失败属于严重错误
- 它不是“优雅降级”，而是直接停仿真

这是很强的工程假设，写文档时必须明确。

## 5. 与 `BBQ` 的最关键差别

`BBQ` 的迁出完成后会形成一个 `BatchRecord`：

```cpp
BatchRecord rec{ m_nextBatchId++, batchpackets, totalPacketSizes, false};
m_BatchesInHbm.insert(rec);
```

而 `BBQ2` 没有这个结构。`BBQ2` 迁出完成后只保留：

- `HbmIndex`
- `pkt2blocks`
- `row2packets`

这决定了后面的 swap-in 也会从“按 batch 回拉”变成“按 row 回拉”。

## 6. swap-out 路径上是否会丢包

### 6.1 正常 swap-out 完成路径不会丢包

在正常情况下，`MoveBatchToHbm()` 只是把包从 SRAM 迁到 HBM：

- `m_sramUsedBytes` 下降
- `location` 从 0 变 1
- 包插入 `HbmIndex`

这条正常路径不是 drop。

### 6.2 但 HBM block 分配失败时，存在异常型“丢包 + 停仿真”路径

```cpp
std::vector<BlockLocation> pktblocks = AllocateHBMBlocks(pktSize);
if(pktblocks.empty()) {
  Simulator::Stop();
  if(!flag){
    isMovingBatchNum--;
    flag = true;
  }
}
...
if (flag) {
  for (const auto& rec : batchpackets) {
    const FidPid& fidpid = std::get<0>(rec);
    FreeHBMBlocks(fidpid);
    ...
    pkt2blocks.erase(fidpid);
    m_packetState.erase(fidpid);
  }
  return;
}
```

这条分支不是正常设计目标，而是异常处理路径：

- 一旦 swap-out 过程中 HBM 分配失败，代码先 `Simulator::Stop()`
- 然后会把已经选中的这批包从 `PacketQueue` 和 `m_packetState` 里清掉

从效果上看，这些包就“消失了”，可以视为异常型丢包；但它和 `DropPacket()` 那种正常容量淘汰不是同一种语义。
