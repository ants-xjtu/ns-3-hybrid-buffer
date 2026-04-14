# Themis 实现细节索引

这组文档不再只讲概念，而是直接按源码解释 Themis 在本仓库里的实现。主线实现是：

- `src/traffic-control/model/SBM_BBQ2.{h,cc}`
- `src/traffic-control/model/SBM_buffer_BBQ2.{h,cc}`

每章都包含三部分：

1. 关键源码摘录
2. 状态变量和执行路径说明
3. 与 `BBQ / DT / basic` 的差异

## 阅读顺序

- `00_code_organization.md`
  先看模块边界、调用链、实验接线
- `02_rank_abstraction.md`
  再看 rank 从哪里来，为什么缓冲器直接吃 `finalRank`
- `04_admission.md` 到 `08_swap_in.md`
  核心的 Themis 缓存逻辑
- `09_end_to_end_semantics.md`
  看一次完整的入队、调度、HBM 异步出队流程
- `10_hbm_batch_access.md`
  看 HBM block 分配和时序模型
- `11_dynamic_rebalancing.md`
  看整个系统什么时候会重新平衡 SRAM / HBM 内容
- `12_sbm_bbq2_function_walkthrough.md`
  如果想直接按 `SBM_BBQ2.cc` 的函数顺序读代码，从这一章开始

## 文件列表

- `00_code_organization.md`
- `01_problem_and_context.md`
- `02_rank_abstraction.md`
- `03_overall_design.md`
- `04_admission.md`
- `05_hbm_write_batching.md`
- `06_offchip_min_rank.md`
- `07_swap_out.md`
- `08_swap_in.md`
- `09_end_to_end_semantics.md`
- `10_hbm_batch_access.md`
- `11_dynamic_rebalancing.md`
- `12_sbm_bbq2_function_walkthrough.md`

## 需要先知道的两个事实

### 1. 仓库里最接近 Themis 的是 `BBQ2`

`BBQ2` 才同时实现了：

- rank-based admission
- off-chip min-rank threshold
- 高水位 swap-out
- 低水位 swap-in
- HBM 批写和 row 级回拉

如果你要回答“`SBM_BBQ2.cc` 里每个函数分别做什么”，请直接看 `12_sbm_bbq2_function_walkthrough.md`。

### 2. 默认实验脚本没有直接挂 `BBQ2`

例如 `scratch/myTopo_SBM.cc` 当前实际挂的是 `SBM_BBQ`：

```cpp
TrafficControlHelper tchAccess, tchBackbone;
tchBackbone.SetRootQueueDisc("ns3::SBM_BBQ",
                             "LinkRate", StringValue(BACKBONE_RATE),
                             "PktSize", UintegerValue(PKTSIZE));
```

因此这些文档讨论的是“仓库中已实现的 Themis 主路径”，不等于“默认实验入口当前就在运行它”。
