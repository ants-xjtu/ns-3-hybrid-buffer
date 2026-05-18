# 1. Themis 在解决什么问题

这一章不再只重复论文目标，而是把论文问题映射到仓库里的具体对象和状态。

## 1. 代码里真的有一套 SRAM + HBM 双层结构

`SBM_buffer_BBQ2.h` 中直接把 SRAM 和 HBM 的规模写死了：

```cpp
static const uint32_t TOTAL_SRAM_BYTES = 5 * 1024 * 1024;
uint32_t m_sramUsedBytes = 0;
uint32_t m_batchSize = 16000;

std::vector<std::vector<std::vector<std::vector<std::vector<bool>>>>> m_hbm;
```

而 `InitializeHBM()` 把 HBM 展开成：

```cpp
m_hbm = std::vector<std::vector<std::vector<std::vector<std::vector<bool>>>>>(16,
        std::vector<std::vector<std::vector<std::vector<bool>>>>(4,
          std::vector<std::vector<std::vector<bool>>>(4,
            std::vector<std::vector<bool>>(1024*32,
              std::vector<bool>(32, false)
            )
          )
        )
      );
```

这行代码对应的物理抽象是：

- 16 个 pseudo-channel
- 每个 PC 4 个 bank group
- 每个 BG 4 个 bank
- 每个 bank 32768 个 row
- 每个 row 32 个 32B 列

所以仓库里讨论的 off-chip buffer 不是抽象“一个大数组”，而是显式地按 HBM 结构建模。

## 2. 论文里的三类问题在代码里分别怎么体现

### Priority inversion

如果没有全局 rank 感知，低优先级包可能继续待在 SRAM。`BBQ2` 用 `m_admissionRankThreshold` 和 `MoveBatchToHbm()` 来避免这件事。

### Head-of-line blocking

根 PIFO 逻辑上总是取最小 rank，但这个包可能实际还在 HBM。`dodequeue()` 里遇到这种情况时会真正产生读延迟，而不是假装零延迟：

```cpp
if (m_buffer->IsPacketInHBM(fidpid)) {
  m_parent->isDequeueing = true;
  latency = m_buffer->CalculateDelay(m_buffer->pkt2blocks[fidpid],
                                     0,
                                     Simulator::Now().GetSeconds());
  Simulator::Schedule(Seconds(latency), &SBM_buffer_BBQ2::FreeHBMBlocks, m_buffer, fidpid);
  Simulator::Schedule(Seconds(latency), &SBM_BBQ2::UnlockDequeue, m_parent, fidpid);
  m_parent->lastHBMpkt = result->pktItem;
  return Pkt(nullptr, -1);
}
```

这段逻辑就是把 “队首包在 HBM 会卡住链路” 明确模拟出来。

### Low off-chip access efficiency

`BBQ2` 不允许 admission 直接单包写 HBM，而是先进入 `m_hbmWriteBuffer` 聚批；回拉时也不是逐包，而是按 row 聚合。这两个点就是代码层面对 HBM locality 的主要优化。

## 3. 当前仓库里哪条实现最像论文 Themis

可以直接从 `README_SBM.md` 和源码中对照出来：

- `basic`
  纯 SRAM
- `BBQ`
  所有包先入 SRAM，再批量迁走
- `BBQ2`
  有 rank-based admission、off-chip min rank、row-based swap-in
- `DT/occamy`
  是 per-flow threshold 路线

因此只从代码机制看，`BBQ2` 才是 Themis 主实现。

## 4. 但默认实验接线不是 `BBQ2`

默认的胖树脚本当前挂的是：

```cpp
tchBackbone.SetRootQueueDisc("ns3::SBM_BBQ",
                             "LinkRate",StringValue(BACKBONE_RATE),
                             "PktSize", UintegerValue(PKTSIZE));
```

单点和 worst-case 脚本甚至挂的是 `SBM_basic`。所以阅读文档时要区分：

- “代码里是否已经实现了 Themis 主逻辑”
- “默认运行脚本是否正在使用它”

这两个问题在当前仓库里答案不同。
