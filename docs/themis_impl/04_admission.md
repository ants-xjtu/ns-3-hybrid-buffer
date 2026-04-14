# 4. Admission：新包如何进 SRAM 或 HBM

这一章只看一条函数：`SBM_buffer_BBQ2::AcceptPacket`。它就是 Themis 在本仓库里的 admission 主入口。

## 1. 关键代码摘录

```cpp
void SBM_buffer_BBQ2::AcceptPacket(Ptr<QueueDiscItem> pkt,
                                   FidPid fidpid,
                                   double rank) {
  const uint32_t pktSize = pkt->GetSize();
  m_pktSizeOf[fidpid] = pktSize;
  m_rankOf[fidpid]    = rank;

  if (rank < m_admissionRankThreshold) {
    PacketQueue.insert(Data{fidpid, pktSize, rank});
    m_sramUsedBytes += pktSize;
    m_packetState[fidpid] = PacketState{0, false};
    while (m_sramUsedBytes >= TOTAL_SRAM_BYTES) {
      DropPacket();
    }
    if (m_sramUsedBytes >= 0.8 * TOTAL_SRAM_BYTES && isMovingBatchNum < 3) {
      isMovingBatchNum++;
      MoveBatchToHbm();
    }
    return;
  }

  m_hbmWriteBuffer.push_back(Data{fidpid, pktSize, rank});
  if (m_hbmWriteBuffer.size() >= HBM_DIRECT_BATCH_SIZE) {
    FlushHbmWriteBuffer();
  }
}
```

## 2. 这段代码真正做了什么

### 第一步：无条件登记大小和 rank

```cpp
m_pktSizeOf[fidpid] = pktSize;
m_rankOf[fidpid]    = rank;
```

这一步发生在 admission 判断之前，所以无论包最终去 SRAM 还是 HBM，系统都会先记住：

- 这个 `fidpid` 多大
- 这个 `fidpid` 的 rank 是多少

后面的 `CompletePullRow()` 就依赖这两个 map 在回拉时重建 `PacketQueue`。

### 第二步：比较的是严格小于

```cpp
if (rank < m_admissionRankThreshold) {
```

这行代码把论文里的 tie-break 明确了：

- `rank < threshold`：进 SRAM
- `rank == threshold`：不进 SRAM，走 HBM 路径
- `rank > threshold`：同样走 HBM

也就是说，仓库实现里的实际规则是“**严格小于才保 SRAM**”。

### 第三步：SRAM 路径不是“只插入”，还会立即引发后续动作

SRAM 路径中有三件必须注意的事：

```cpp
PacketQueue.insert(Data{fidpid, pktSize, rank});
m_sramUsedBytes += pktSize;
m_packetState[fidpid] = PacketState{0, false};
```

这里同时更新了：

- 排序索引 `PacketQueue`
- 容量计数 `m_sramUsedBytes`
- 位置状态 `m_packetState`

紧接着还有两个后续动作：

```cpp
while (m_sramUsedBytes >= TOTAL_SRAM_BYTES) {
  DropPacket();
}
if (m_sramUsedBytes >= 0.8 * TOTAL_SRAM_BYTES && isMovingBatchNum < 3) {
  isMovingBatchNum++;
  MoveBatchToHbm();
}
```

含义分别是：

- **硬容量保护**
  超容量就先 drop
- **高水位迁移**
  达到 80% 就开始主动 swap-out

因此 admission 不是“只负责放置”，而是 admission 完成时就可能立刻触发下一轮重平衡。

## 3. HBM 路径不是直接写 HBM

如果比较失败，代码只有两句：

```cpp
m_hbmWriteBuffer.push_back(Data{fidpid, pktSize, rank});
if (m_hbmWriteBuffer.size() >= HBM_DIRECT_BATCH_SIZE) {
  FlushHbmWriteBuffer();
}
```

这里的关键信息是：

- 先进入 `m_hbmWriteBuffer`
- 缓冲到 `HBM_DIRECT_BATCH_SIZE = 10` 个包再统一 flush

所以 admission 路径上的 off-chip 写是“**直写聚批**”，不是单包同步写。

## 4. threshold 从哪里来

admission 判断依赖 `m_admissionRankThreshold`。这个值在代码里由 `UpdateAdmissionThreshold()` 维护：

```cpp
void SBM_buffer_BBQ2::UpdateAdmissionThreshold() {
  m_admissionRankThreshold = HbmIndex.empty() ? std::numeric_limits<double>::infinity()
                                              : std::get<2>(*HbmIndex.begin());
}
```

这里直接把论文里的 “Off-chip Min Rank” 落成了：

- HBM 空：阈值是无穷大，所以所有新包都先入 SRAM
- HBM 非空：阈值就是 `HbmIndex` 中最小的 rank

这就是为什么 admission 能做到“直接和 HBM 中当前最紧急包比较”。

## 5. 与其他变体的关键差异

### `BBQ`

`BBQ` 的 `AcceptPacket` 只有一行：

```cpp
void SBM_buffer_BBQ::AcceptPacket(Ptr<QueueDiscItem> pkt, FidPid fidpid, double rank) {
  uint32_t pktSize = pkt->GetSize();
  AllocateSram(pktSize, fidpid, rank);
}
```

意思是：

- 完全没有 admission threshold
- 所有包都先进 SRAM

### `DT` / `occamy`

它们不是拿包 rank 和 off-chip min rank 比，而是拿：

- per-flow 队列长度
- `alpha * 剩余 SRAM`

做门限比较。这和 Themis 的全局 rank-based admission 是两条不同路线。

## 6. 在 admission 相关路径上，丢包会发生在哪里

这一点需要严格区分“真实删包”和“只是统计丢包数”。

### 6.1 真正的 SRAM 丢包点：`DropPacket()`

`AcceptPacket()` 在新包进入 SRAM 后会立即检查总容量：

```cpp
while (m_sramUsedBytes >= TOTAL_SRAM_BYTES) {
  DropPacket();
}
```

真正执行删除的是：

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

这说明正常路径上的真实丢包规则是：

- 只会从 **SRAM** 丢
- 丢掉的是 **当前 rank 最大** 且 **没有处于迁移中** 的包

### 6.2 admission 失败走 HBM 时，不会立刻单独丢包

如果 `rank >= m_admissionRankThreshold`，包先进入 `m_hbmWriteBuffer`，并不会在 `AcceptPacket()` 里直接丢弃。

真正可能丢的是后续 flush 过程，这一部分放在 `05_hbm_write_batching.md` 里详述。
