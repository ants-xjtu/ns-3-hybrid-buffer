# 11. 动态重平衡：Themis 不只是 arrival-time 决策

这一章专门解释一个很容易被忽略的点：`BBQ2` 不是在 arrival 那一刻做完一次放置就结束，而是在多个事件点持续重排 SRAM / HBM 内容。

## 1. 初始化时只启动了出队轮询，没有启动后台 `TryBufferMove`

先看初始化代码：

```cpp
void SBM_BBQ2::InitializeParams(void)
{
  m_linkRate = DataRate (m_linkRateString);
  ReadScheduleAlgo(SCHEDULING_ALGORITHM, m_scheduler);
  delay = Seconds ((double)m_pktSize / (m_linkRate.GetBitRate()/8));
  m_lastExitTime = Seconds(0);
  Time firstdelay = Seconds(2.0000);
  Simulator::Schedule (firstdelay, &SBM_BBQ2::TryDequeue, this);
}
```

注意这里只有：

- `TryDequeue`

没有：

- `TryBufferMove`

而 `TryBufferMove()` 本身明明写好了：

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

这说明一个非常重要的实现事实：

- 代码里存在“后台周期纠偏”的设计
- 但当前运行路径默认没有启用它

## 2. 当前实际生效的是事件驱动式重平衡

虽然后台扫描没开，系统仍然会在很多事件点重平衡。

### 2.1 新包进入 SRAM 时

```cpp
if (m_sramUsedBytes >= 0.8 * TOTAL_SRAM_BYTES && isMovingBatchNum < 3) {
  isMovingBatchNum++;
  MoveBatchToHbm();
}
```

这意味着：

- admission 本身就可能触发 swap-out

### 2.2 SRAM 包被发走时

```cpp
if(m_sramUsedBytes < (0.5*TOTAL_SRAM_BYTES) && isPullingBatchNum < 3){
  isPullingBatchNum++;
  PullRowFromHbm();
}
```

这意味着：

- 一次 SRAM 命中出队本身就可能触发 swap-in

### 2.3 HBM block 释放时

`FreeHBMBlocks()` 里两个方向都会被检查：

```cpp
if(m_sramUsedBytes < (0.5*TOTAL_SRAM_BYTES) && isPullingBatchNum < 3){
  isPullingBatchNum++;
  PullRowFromHbm();
}
if ((m_sramUsedBytes >= 0.8*TOTAL_SRAM_BYTES) && isMovingBatchNum < 3) {
  isMovingBatchNum++;
  MoveBatchToHbm();
}
```

这段代码非常有代表性，因为它说明：

- 一个 HBM 读/写完成回调结束后
- 系统会立即再次判断是该继续回拉，还是该继续迁出

所以整个算法是闭环的。

## 3. 回拉完成后也可能再次触发迁出

```cpp
while (m_sramUsedBytes >= TOTAL_SRAM_BYTES) {
  DropPacket();
}
if (m_sramUsedBytes >= 0.8 * TOTAL_SRAM_BYTES && isMovingBatchNum < 3) {
  isMovingBatchNum++;
  MoveBatchToHbm();
}
```

这段来自 `CompletePullRow()`。它的含义是：

- 这次 swap-in 并不保证系统“稳定下来”
- 如果读回来的包太多，马上又可能触发 swap-out

所以 `BBQ2` 的动态行为不是线性的：

- 不是“先 admission，后面偶尔迁移一次”
- 而是每个关键事件都可能引出下一轮动作

## 4. 这才是它和 spillover-only 方案的本质区别

传统 spillover-only 的逻辑大致是：

- arrival 决定包去 SRAM 还是 DRAM
- 决定后基本不再改

而当前 `BBQ2` 代码的实际行为是：

- arrival 时决定初始去向
- SRAM 高水位时，重新把高 rank 包迁去 HBM
- SRAM 低水位时，再把 HBM 中最紧急的数据拉回
- HBM 完成回调时，又会立即检查下一轮是否需要继续迁移

所以更精确地描述本仓库实现，应写成：

> `BBQ2` 是一个事件驱动的闭环重平衡系统，而不是 arrival-only placement。

## 5. 还要加一个现实前提

虽然 `BBQ2` 主路径已经实现了这套重平衡逻辑，但默认 `scratch` 入口并没有挂 `SBM_BBQ2`。因此如果文档直接说“当前默认实验就在运行 Themis 完整闭环”，那是不准确的。

准确说法应该是：

- 仓库中已经有 `BBQ2` 这条完整的 Themis 主实现
- 但默认实验脚本当前主要挂的是 `BBQ` 或 `basic`

这也是为什么读源码和看默认实验结果时，行为可能对不上。
