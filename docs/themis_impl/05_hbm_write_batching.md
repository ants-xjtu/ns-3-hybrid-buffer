# 5. HBM 直写批处理：新包不是立刻单写到 HBM

这一章只解释 admission 走 HBM 的那条路径，也就是：

- `m_hbmWriteBuffer`
- `FlushHbmWriteBuffer`
- `CompleteFlushHbmWriteBuffer`

## 1. 直写批缓冲是显式状态，不是隐含行为

头文件里定义得很清楚：

```cpp
static const size_t HBM_DIRECT_BATCH_SIZE = 10;
std::vector<Data> m_hbmWriteBuffer;
void FlushHbmWriteBuffer();
```

这意味着：

- admission 失败的包不会立即进 `HbmIndex`
- 它们先停在 `m_hbmWriteBuffer`
- 缓冲到 10 个后才会统一分配 HBM block 并计算写延迟

## 1.0 先区分两种不同的 “batch”

这是当前代码里最容易混淆的地方。

头文件里同时存在两个量：

```cpp
uint32_t m_batchSize = 16000;
...
static const size_t HBM_DIRECT_BATCH_SIZE = 10;
```

它们不是一回事：

- `m_batchSize = 16000`
  只用于 `MoveBatchToHbm()`，也就是 **swap-out** 时按总字节数挑一批 SRAM 包迁去 HBM
- `HBM_DIRECT_BATCH_SIZE = 10`
  只用于 `m_hbmWriteBuffer`，也就是 **admission 直写 HBM** 时按“包数”聚一批再 flush

所以如果你说“一个 HBM batch 是 16KB”，这在当前 `BBQ2` 实现里只对 **swap-out batch** 成立；对 **admission 直写 batch** 并不成立。

## 1.0.1 admission 直写 batch 默认是“10 个包”，不是“16KB”

`AcceptPacket()` 里控制 flush 的条件只有：

```cpp
if (m_hbmWriteBuffer.size() >= HBM_DIRECT_BATCH_SIZE) {
    FlushHbmWriteBuffer();
}
```

也就是说 admission 直写路径的 batch 大小是：

- **按包数计**
- 默认 **10 个包**

而不是：

- 按总字节数凑到 16KB 再写

## 1.0.2 如果 10 个包的总 payload 不到 16KB，会怎么处理

当前代码**不会**：

- 继续等到总字节数满 16KB
- 也不会给整批补零凑到 16KB

它会在“包数达到 10”时立刻 flush，然后对这 10 个包逐个分配 HBM block。

真正决定这批写入占用多少 HBM 空间的，是每个包的 `AllocateHBMBlocks(pktSize)` 结果，而不是一个固定 16KB 的 batch padding。

## 1.0.3 每个包都会先按 block 对齐，再汇总成整批写请求

核心代码是：

```cpp
const uint32_t blockSize = 32;
uint32_t neededBlocks = (pktSize + blockSize - 1) / blockSize;
neededBlocks = ((neededBlocks + 15) / 16) * 16;
```

这意味着每个包都会先经历两层对齐：

1. 按 32B block 向上取整
2. 再把 block 数补齐到 16 的倍数

因此 admission 直写 batch 的“实际 HBM 占用字节数”是：

- 先对每个包单独对齐
- 再把这些包的 block 合起来

而不是简单的 `10 * 原始 pktSize`，也不是固定 16KB。

## 1.0.4 一个具体例子

如果包长是常见的 `1448B`：

- 原始 block 数：`ceil(1448 / 32) = 46`
- 对齐到 16 的倍数后：`48`
- 实际 HBM block 空间：`48 * 32 = 1536B`

那么 10 个这样的包 flush 时：

- 原始 payload 总量：`14480B`
- 实际分配的 HBM block 总量：`15360B`

所以它仍然不是 16KB 整，只是接近 16KB。

如果包更小，比如几十字节，那么每个包经过对齐后的开销比例会更大，10 个包的总 HBM block 量可能远小于 16KB，也可能和原始 payload 相差很大。

## 1.1 如果一直攒不满 10 个，当前代码不会自动 flush

`AcceptPacket()` 里唯一会主动调用 `FlushHbmWriteBuffer()` 的地方就是：

```cpp
m_hbmWriteBuffer.push_back(Data{fidpid, pktSize, rank});

if (m_hbmWriteBuffer.size() >= HBM_DIRECT_BATCH_SIZE) {
    FlushHbmWriteBuffer();
} else {


}
```

结合全文件搜索结果可以确认：

- `FlushHbmWriteBuffer()` 只有这一处调用
- 没有超时触发
- 没有后台定时触发
- 没有在 `DoDequeue()` 里顺手触发
- 也没有仿真结束前的兜底触发

因此在当前 `BBQ2` 代码里：

> **HBM 直写 batch 只会在攒到 10 个包时自动 flush。**

如果这个 batch 一直攒不满 10 个，那么这些包就会一直停留在 `m_hbmWriteBuffer` 里。

## 1.2 没攒满时，这些包在系统里处于什么状态

这部分很关键，因为它们不是“暂存在 HBM 中”，而是“还没真正进入可服务状态”。

在 `AcceptPacket()` 里，这些包只做了两件事：

```cpp
m_pktSizeOf[fidpid] = pktSize;
m_rankOf[fidpid]    = rank;
m_hbmWriteBuffer.push_back(Data{fidpid, pktSize, rank});
```

但它们**还没有**：

- 插入 `m_packetState`
- 插入 `HbmIndex`
- 插入 `row2packets`
- 生成 `pkt2blocks`

而 `IsPacketInBuffer()` 的判断只有：

```cpp
bool SBM_buffer_BBQ2::IsPacketInBuffer(FidPid fidpid)
{
  auto it = m_packetState.find(fidpid);
  return it != m_packetState.end();
}
```

所以对调度器来说，这类包的状态是：

- root PIFO 里已经有它们的 `PifoItem`
- 但缓冲器认为它们“还不在 buffer 里”

## 1.3 如果一直不 flush，会对出队产生什么影响

`dodequeue()` 遇到这种包时会走这条分支：

```cpp
if (m_buffer->IsPacketInBuffer(fidpid)) {
  rootQ.pifo_queue.pop();
  found = true;
  break;
} else {
  if (m_buffer->m_packetState.find(fidpid) == m_buffer->m_packetState.end())
  {
    DropNum++;
  }
  rootQ.pifo_queue.pop();
  ...
}
```

这意味着：

- 如果一个“还躺在 `m_hbmWriteBuffer`、尚未 flush”的包先到达了 root PIFO 队首
- 调度器会把它当成一个“缓冲器里不存在的旧项”弹掉
- 并记一次 `DropNum++`

所以在当前实现中，“一直攒不满 10 个”不会触发一个后续自动 flush，而是会导致这批包长期悬空；一旦它们先来到逻辑队首，就会被调度器视为失效项跳过。

## 1.4 这是不是说明这些包被真正清理掉了

还不是完全一样的语义。

因为当它们被 root PIFO 弹掉时：

- `m_hbmWriteBuffer` 里的条目并没有同步删除
- `m_pktSizeOf / m_rankOf` 里的记录也还在

也就是说，这更像是一个实现缺口：

- 从调度角度看，这些包已经无法再被正常发送
- 但从缓存数据结构看，它们还残留在“待 flush”的写缓冲里

如果后续又有新包到来，把 `m_hbmWriteBuffer` 补到 10 个，代码仍然会尝试统一 flush 它们；只是此时这些旧包对应的 PIFO 项可能已经被提前弹掉，逻辑和物理状态会不再一致。

## 2. `FlushHbmWriteBuffer` 的关键代码

```cpp
void SBM_buffer_BBQ2::FlushHbmWriteBuffer() {
  if (m_hbmWriteBuffer.empty()) return;

  if (isEnqueingBatchNum >= 3) {
    for (const auto& data : m_hbmWriteBuffer) {
      FidPid fidpid = std::get<0>(data);
      m_pktSizeOf.erase(fidpid);
      m_rankOf.erase(fidpid);
      dropNum++;
    }
    m_hbmWriteBuffer.clear();
    return;
  }

  isEnqueingBatchNum++;
  std::vector<BlockLocation> totalBatchBlocks;
  std::vector<BatchWriteItem> successItems;

  for (const auto& data : m_hbmWriteBuffer) {
    FidPid fidpid = std::get<0>(data);
    uint32_t pktSize = std::get<1>(data);
    std::vector<BlockLocation> locs = AllocateHBMBlocks(pktSize);

    if (locs.empty()) {
      PacketQueue.insert(data);
      m_sramUsedBytes += pktSize;
      m_packetState[fidpid] = PacketState{0, false};
      while (m_sramUsedBytes >= TOTAL_SRAM_BYTES) {
        DropPacket();
      }
    } else {
      successItems.push_back(std::make_pair(data, locs));
      totalBatchBlocks.insert(totalBatchBlocks.end(), locs.begin(), locs.end());
    }
  }

  m_hbmWriteBuffer.clear();
  ...
  double writeDelay = CalculateDelay(totalBatchBlocks, true, Simulator::Now().GetSeconds());
  Simulator::Schedule(Seconds(writeDelay),
                      &SBM_buffer_BBQ2::CompleteFlushHbmWriteBuffer,
                      this, successItems);
}
```

## 3. 这段代码的执行语义

### 3.1 并发写批超过 3 时直接丢包

```cpp
if (isEnqueingBatchNum >= 3) { ... dropNum++; ... }
```

这是一个非常工程化的实现细节：

- 如果同时在飞的 HBM 直写批已经达到 3 个
- 当前缓冲里的包就不再等待，而是直接被丢掉

论文没有这个限制，这是仓库实现为了控制并发 HBM 任务引入的策略。

### 3.2 分配 block 失败时，包会退回 SRAM

```cpp
if (locs.empty()) {
  PacketQueue.insert(data);
  m_sramUsedBytes += pktSize;
  m_packetState[fidpid] = PacketState{0, false};
  while (m_sramUsedBytes >= TOTAL_SRAM_BYTES) {
    DropPacket();
  }
}
```

这段逻辑说明：

- admission 判定“理论上应该去 HBM”
- 但如果 HBM 空间分配失败
- 代码并不会直接丢掉它，而是退回 SRAM，再交给 SRAM 容量保护逻辑处理

所以这里的 HBM 直写路径有一个隐藏回退分支。

### 3.3 写延迟是整批一起算

```cpp
totalBatchBlocks.insert(totalBatchBlocks.end(), locs.begin(), locs.end());
double writeDelay = CalculateDelay(totalBatchBlocks, true, Simulator::Now().GetSeconds());
```

写延迟不是对每个包分别算再相加，而是把所有 block 合成一个大任务交给 `CalculateDelay()`。这就是论文中“batch write”在代码里的真正落点。

## 4. 写完成后，包才真正算进 HBM

完成回调如下：

```cpp
void SBM_buffer_BBQ2::CompleteFlushHbmWriteBuffer(std::vector<BatchWriteItem> successItems) {
  for (const auto& item : successItems) {
    Data data = item.first;
    std::vector<BlockLocation> locs = item.second;
    FidPid fidpid = std::get<0>(data);

    pkt2blocks[fidpid] = locs;
    m_packetState[fidpid] = PacketState{1, false};

    IndexRowsForPacket(fidpid, locs);
    auto it = HbmIndex.insert(data);
    hbmIter[fidpid] = it;
  }

  UpdateAdmissionThreshold();
  UpdateSramStats();
  isEnqueingBatchNum--;
}
```

只有到了这里，包才真正完成四件事：

- `pkt2blocks` 有了 block 映射
- `location` 变成 HBM
- `row2packets` 建好反向索引
- `HbmIndex` 能参与 off-chip min rank 计算

所以从 admission 到“被认为是 HBM 包”之间，其实隔着一个异步完成回调。

## 5. block 分配并不是简单的线性地址写

`AllocateHBMBlocks()` 的关键代码如下：

```cpp
const uint32_t blockSize = 32;
uint32_t neededBlocks = (pktSize + blockSize - 1) / blockSize;
neededBlocks = ((neededBlocks + 15) / 16) * 16;

std::vector<uint32_t> blocksPerPC(pc_size, neededBlocks / pc_size);
for (uint32_t i = 0; i < neededBlocks % pc_size; ++i) {
  blocksPerPC[i]++;
}

auto try_allocate_row =
    [&](uint32_t pc, uint32_t bg, uint32_t bank, uint32_t row,
        uint32_t toAlloc,
        std::vector<BlockLocation>& outAllocated) -> bool {
      ...
      for (uint32_t col = 0; col < col_size && temp.size() < toAlloc; ++col) {
        if (!m_hbm[pc][bg][bank][row][col]) {
          temp.emplace_back(pc, bg, bank, row, col);
        }
      }
      ...
    };
```

这段代码表明：

- 包先被切成 32B block
- block 数补齐到 16 的倍数
- 再在 16 个 pseudo-channel 间做条带化
- 每个 PC 内尽量把自己那份 block 放到同一个 row

所以本仓库实现的“连续写”本质上是：

- **跨 PC 均匀分布**
- **每个 PC 内保持 row 局部性**

这比论文里抽象说“写连续地址”更底层、更接近 HBM 实体组织。

## 6. 直写批处理路径上的真实丢包点

这条路径上有两类结果要分开看。

### 6.0 `isEnqueingBatchNum` 到底表示什么

头文件里它只是一个计数器：

```cpp
std::multiset<Data, PktComp> PacketQueue;
int isEnqueingBatchNum = 0;
int isMovingBatchNum = 0;
int isPullingBatchNum = 0;
```

但结合 `FlushHbmWriteBuffer()` 的读写点，它的真实语义其实很明确：

```cpp
if (isEnqueingBatchNum >= 3) {
  ...
  m_hbmWriteBuffer.clear();
  return;
}

isEnqueingBatchNum++;
...
if (writeDelay > 0.0) {
  Simulator::Schedule(Seconds(writeDelay),
                      &SBM_buffer_BBQ2::CompleteFlushHbmWriteBuffer,
                      this, successItems);
} else {
  CompleteFlushHbmWriteBuffer(successItems);
}
...
void SBM_buffer_BBQ2::CompleteFlushHbmWriteBuffer(...) {
  ...
  isEnqueingBatchNum--;
}
```

因此它不是“当前 buffer 里有多少包”，而是：

> **当前已经发起、但还没有完成的 HBM 直写 batch 数量。**

也可以把它理解成：

- `m_hbmWriteBuffer`
  是“正在等着被发起”的新 batch
- `isEnqueingBatchNum`
  是“已经发起、正在飞行中的 batch 数”

### 6.0.1 为什么 `>= 3` 就会丢包

从代码上看，原因非常直接：作者给 HBM admission 直写路径加了一个并发上限，最多允许 3 个在飞 batch。

一旦达到上限：

```cpp
if (isEnqueingBatchNum >= 3) {
  ...
  dropNum++;
  ...
  return;
}
```

当前准备 flush 的这批包不会等待，不会排队，也不会回退成“以后再写”，而是直接被丢掉。

所以这里的 `3` 不是由论文公式推出来的阈值，而是仓库实现里的工程性并发限制。

### 6.0.2 被丢掉的到底是哪一批包

被丢掉的是：

- **当前 `m_hbmWriteBuffer` 里这批准备 flush 的包**

不是：

- 已经在飞的那 3 个老 batch
- 也不是 `HbmIndex` 里已经成功落到 HBM 的包

换句话说，丢的是**新到达并且被 admission 判定为应该走 HBM、但此刻还没来得及真正发起写入的那一批包**。

这一点可以直接从代码看出来，因为被遍历和清空的是当前的 `m_hbmWriteBuffer`：

```cpp
for (const auto& data : m_hbmWriteBuffer) {
  FidPid fidpid = std::get<0>(data);
  m_pktSizeOf.erase(fidpid);
  m_rankOf.erase(fidpid);
  dropNum++;
}
m_hbmWriteBuffer.clear();
```

### 6.1 并发直写批过多时，会直接丢掉整批缓冲中的包

```cpp
if (isEnqueingBatchNum >= 3) {
  for (const auto& data : m_hbmWriteBuffer) {
    FidPid fidpid = std::get<0>(data);
    m_pktSizeOf.erase(fidpid);
    m_rankOf.erase(fidpid);
    dropNum++;
  }
  m_hbmWriteBuffer.clear();
  return;
}
```

这是一个真实丢包点，含义是：

- 这些包还没进入 SRAM
- 也还没进入 `HbmIndex`
- 当正在执行的 HBM 直写批已经达到 3 个时，当前 `m_hbmWriteBuffer` 整批被丢掉

这里的 `dropNum++` 对应的是**真实丢包**，不是单纯记账。

### 6.2 HBM block 分配失败时，不是立刻丢，而是退回 SRAM

```cpp
if (locs.empty()) {
  PacketQueue.insert(data);
  m_sramUsedBytes += pktSize;
  m_packetState[fidpid] = PacketState{0, false};
  while (m_sramUsedBytes >= TOTAL_SRAM_BYTES) {
    DropPacket();
  }
}
```

这里要非常小心区分：

- `AllocateHBMBlocks()` 失败本身 **不是直接丢包**
- 包会先退回 SRAM
- 真正的丢包如果发生，是随后 `DropPacket()` 因 SRAM 超容量而触发

所以这是一个**间接触发丢包**的分支，不是直接 drop。
