# 8. Swap-In：SRAM 低水位时，从 HBM 回拉最紧急的一组包

Themis 论文把 swap-in 说成“从 HBM 里选代表 rank 最小的 batch”。本仓库的 `BBQ2` 实现更具体：它实际按 **seed packet + row 扩展** 回拉。

## 1. 低水位触发点在 `PopFromWorking()`

先给出触发总结。当前 `BBQ2` 里，`PullRowFromHbm()` 的实际触发点只有两类，而且都要求：

- `m_sramUsedBytes < 0.5 * TOTAL_SRAM_BYTES`
- `isPullingBatchNum < 3`

### 1.1 触发点 A：SRAM 命中出队后，SRAM 低于 50%

```cpp
void SBM_buffer_BBQ2::PopFromWorking(FidPid fidpid) {
  ...
  m_packetState.erase(fidpid);
  if(m_sramUsedBytes < (0.5 * TOTAL_SRAM_BYTES) && isPullingBatchNum < 3){
    isPullingBatchNum++;
    PullRowFromHbm();
  }
}
```

因此最典型的 swap-in 触发时机是：

- 一个包从 SRAM 被真正取走
- SRAM occupancy 掉到 50% 以下
- 当前没有太多并发回拉

然后系统立即尝试从 HBM 拉一批包回来。

### 1.2 触发点 B：`FreeHBMBlocks()` 完成后，SRAM 仍低于 50%

```cpp
if(m_sramUsedBytes < (0.5*TOTAL_SRAM_BYTES) && isPullingBatchNum < 3){
  isPullingBatchNum++;
  PullRowFromHbm();
}
```

这条路径意味着：

- 一次 HBM 读完成、一次回拉完成，或者一次迁移释放了 block 之后
- 系统会重新检查 SRAM occupancy
- 如果仍然偏低，就继续发起下一轮 swap-in

所以 swap-in 在这份实现里不是一次性动作，而是可能在完成回调里连续级联触发。

先看 SRAM 命中出队后的逻辑：

```cpp
void SBM_buffer_BBQ2::PopFromWorking(FidPid fidpid) {
  ...
  m_packetState.erase(fidpid);
  if(m_sramUsedBytes < (0.5 * TOTAL_SRAM_BYTES) && isPullingBatchNum < 3){
    isPullingBatchNum++;
    PullRowFromHbm();
  }
}
```

这里的语义很直接：

- 只要一个 SRAM 包被真正拿走
- 当前 SRAM 占用降到 50% 以下
- 且当前没有太多并发回拉

就触发 `PullRowFromHbm()`。

`FreeHBMBlocks()` 里也有同样的触发逻辑，所以“释放 HBM block”本身也可能引发下一轮回拉。

## 2. swap-in 先选一个最小 rank 的 seed 包

```cpp
FidPid seedfp = 0;
bool foundSeed = false;

for (auto it = HbmIndex.begin(); it != HbmIndex.end(); ++it) {
  FidPid candidateFp = std::get<0>(*it);
  auto sit = m_packetState.find(candidateFp);
  if (sit != m_packetState.end() && sit->second.ispacketMoving == 0) {
    seedfp = candidateFp;
    foundSeed = true;
    break;
  }
}
```

这段代码说明：

- 选择器不是 batch id
- 而是 `HbmIndex` 里的第一个可用包

也就是说：

- 先按 HBM 全局最小 rank 选出一个 seed packet
- 再从 seed packet 扩展到整个读回集合

这一步是 `BBQ2` 和论文抽象之间最重要的实现细化。

## 3. 回拉集合不是“同 batch”，而是“同 row”

选完 seed 后，代码先取 seed 占用的所有 row：

```cpp
std::unordered_set<RowKey, RowKeyHash> rows;
for (const auto& loc : itb->second) {
  rows.insert(RowKey{loc.pc,loc.bg,loc.bank,loc.row});
}
```

然后到 `row2packets` 里扩展：

```cpp
std::vector<FidPid> toMove;
for (const auto& r : rows) {
  auto rit = row2packets.find(r);
  if (rit == row2packets.end()) continue;
  for (auto fp : rit->second) {
    if(hbmIter.find(fp)==hbmIter.end()){
      continue;
    }
    auto sit = m_packetState.find(fp);
    if (sit != m_packetState.end() &&
        sit->second.location == 1 &&
        sit->second.ispacketMoving == 0) {
      sit->second.ispacketMoving = 1;
      toMove.push_back(fp);
    }
  }
}
```

这意味着当前实现真正回拉的是：

- 与 seed packet 共享 row 的所有可用 HBM 包

所以 `BBQ2` 的 swap-in 粒度不是显式 batch，而是 row-local group。

## 4. 读延迟也是整组一起算

```cpp
std::vector<BlockLocation> allBlocks;
for (auto fp : toMove) {
  auto it = pkt2blocks.find(fp);
  if (it != pkt2blocks.end()) {
    const auto& v = it->second;
    allBlocks.insert(allBlocks.end(), v.begin(), v.end());
  }
}
double readlatency = 0.0;
if (!allBlocks.empty()) {
  readlatency = CalculateDelay(allBlocks, false, Simulator::Now().GetSeconds());
}
```

所以 swap-in 不是逐包读回，而是：

- 先把整组 block 汇总
- 再统一调用一次 HBM 时序模型

这也是它和论文中 “batch read” 对应的地方。

## 5. 读完成后，包被重新插回 `PacketQueue`

```cpp
void SBM_buffer_BBQ2::CompletePullRow(std::vector<FidPid> toMove) {
  for (auto fp : toMove) {
    FreeHBMBlocks(fp);

    const uint32_t sz = m_pktSizeOf[fp];
    const double   rk = m_rankOf[fp];
    PacketQueue.insert(Data{fp, sz, rk});
    m_sramUsedBytes += sz;

    auto sit = m_packetState.find(fp);
    if (sit != m_packetState.end()) sit->second.ispacketMoving = 0;
  }
  while (m_sramUsedBytes >= TOTAL_SRAM_BYTES) {
    DropPacket();
  }
  if (m_sramUsedBytes >= 0.8 * TOTAL_SRAM_BYTES && isMovingBatchNum < 3) {
    isMovingBatchNum++;
    MoveBatchToHbm();
  }
  isPullingBatchNum--;
}
```

这里要注意两个细节：

### 5.1 `FreeHBMBlocks(fp)` 会先把 location 从 HBM 改成 SRAM

所以 `CompletePullRow()` 再插入 `PacketQueue` 时，状态已经不是 off-chip 包了。

### 5.2 回拉不是最终动作，回拉后还可能立刻再次 swap-out

如果这次回拉把 SRAM 又顶到了高水位，代码会马上：

- `DropPacket()` 或
- `MoveBatchToHbm()`

这说明 Themis 的 swap-in 不是单向动作，而是闭环重平衡的一部分。

## 6. 与 `BBQ` 的关键差异

`BBQ` 选的是 `BatchRecord` 里最小 representative rank 的 batch：

- `BBQ`：batch 是显式对象
- `BBQ2`：batch 概念被 row-local group 取代

所以如果要精确描述本仓库实现，就不能简单写“BBQ2 按 batch 回拉”，必须写成：

> 先按 HBM 最小 rank 选 seed packet，再把 seed 所在 row 的包作为一次回拉集合。
