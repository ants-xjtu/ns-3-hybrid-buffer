# ns-3 实验配图脚本

图 14–17、26–30 共 9 张纯 ns-3 图、24 个论文面板。绘图入口默认从 `results/` 读取 [tools](../examples/hybrid-buffer/tools/) 生成的 CSV，将 PDF 写到 `figures/`。已有汇总表时可直接画图，无需运行仿真或保留 `data/runs/`。图 24、25 的硬件交叉验证有独立的数据要求，见文末。

Python 依赖可用 `python3 -m pip install matplotlib numpy pandas` 安装。字体、字号、线宽、坐标轴、图例和 PDF 默认值见 [paper.mplstyle](lib/py/plot/paper.mplstyle)，配色、标记、画布与保存函数见 [plot.py](lib/py/plot/plot.py)。样式启用了 `text.usetex`，需要可供 Matplotlib 调用的 LaTeX 环境。仅在为图 27–29 请求 PNG 预览时，相关脚本还会调用 Poppler 的 `pdftoppm`。

## 用已有汇总快速出图

从仓库根目录运行命令，并保留仓库内的 `examples/hybrid-buffer/tools/`。当前论文配置共需 19 份输入 CSV。两个骨干网工作负载各用一张跨负载 BM 表和八张逐负载 VOQ 表，AI 工作负载使用一张拓扑级汇总表。

```text
results/
├── star-sim-backbone/
│   ├── sndlib-traffic-matrix/<场景>/<配置>/data/summary/
│   │   ├── across-load/bm-summary.csv
│   │   └── by-load/<负载如 50G-20%>/voq-hit-rate-summary.csv
│   └── mawi-trace/<场景>/<配置>/data/summary/
│       ├── across-load/bm-summary.csv
│       └── by-load/<负载如 20%>/voq-hit-rate-summary.csv
└── leaf-spine-ai-workload/8x16x8-400g/summary/ai-workload-summary.csv
```

[骨干网读取器](hybrid_buffer/exp/backbone/summary.py) 也支持运行脚本默认的 `traffic-matrix/` 和 `pcap-trace/` 目录名。每个工作负载应只匹配一个场景。如果同一工作负载有多个场景，可将选定场景的 `data/summary/` 放在 `<输入根目录>/{sndlib,mawi-trace}/data/summary/`，用 `--data-dir <输入根目录>` 指定。显式选择的目录优先。图 27–29 的联合入口也从同一个输入根目录读取 `leaf-spine-ai-workload/`。

```bash
# 图 14
python3 -m scripts.hybrid_buffer.exp.backbone.plot

# 图 15、16
python3 -m scripts.hybrid_buffer.exp.leaf_spine_ai.plot --groups 64 --message-sizes 32 64 128 256
python3 -m scripts.hybrid_buffer.exp.leaf_spine_ai.loss_plot --groups 64 --message-sizes 32 64 128 256

# 图 17
python3 -m scripts.hybrid_buffer.exp.ablation.plot

# 图 26
python3 -m scripts.hybrid_buffer.exp.backbone.original_themis_hit

# 图 27–29
python3 -m scripts.hybrid_buffer.exp.themis_selection.plot

# 图 30
python3 -m scripts.hybrid_buffer.exp.backbone.selected_themis_hit
```

所有入口都支持 `--data-dir` 和 `--output-dir`。用 `--aux-dir` 指定独立的辅助目录保存 PNG、绘图数据和来源记录，每个入口应使用不同的辅助目录。图 14 默认将辅助输出放在 `results/backbone/`，同时生成缓冲区占用图。图 15 还会生成两张未归一化的 CCT 图。可以用 `python3 -m scripts.hybrid_buffer.exp.backbone.plot --sram-hit-rate` 一次绘制图 26 和图 30。

## 图号、脚本和论文采用的面板

下表的脚本路径相对 `scripts/hybrid_buffer/exp/`。花括号内的名字按面板顺序展开。图 27–29 的 `<组>` 依次为 `fixed-in0p25`、`fixed-out8`、`fixed-ratio32`、`varying-ratio`，具体参数见 [themis_selection/config.py](hybrid_buffer/exp/themis_selection/config.py)。

| 图号 | 入口与用途 | 论文采用的 PDF |
| --- | --- | --- |
| 14 | [backbone/plot.py](hybrid_buffer/exp/backbone/plot.py) 绘制骨干网丢包率 | `backbone-{mawi,sndlib}-packet-loss.pdf` |
| 15 | [leaf_spine_ai/plot.py](hybrid_buffer/exp/leaf_spine_ai/plot.py)，64 台服务器的平均、最大归一化 CCT | `leaf-spine-ai-group-64-normalized-{average,max}-cct.pdf` |
| 16 | [leaf_spine_ai/loss_plot.py](hybrid_buffer/exp/leaf_spine_ai/loss_plot.py)，同一工作负载的平均、最差交换机丢包率 | `leaf-spine-ai-group-64-{average,worst}-packet-loss.pdf` |
| 17 | [ablation/plot.py](hybrid_buffer/exp/ablation/plot.py)，骨干网丢包率随 BBM 组件启用情况的变化 | `ablation-{mawi,sndlib}-packet-loss.pdf` |
| 24 | [differentiation/plot.py](hybrid_buffer/exp/differentiation/plot.py)，场景 2 的 BBM 硬件与仿真曲线 | `differentiation-crosscheck-bbm-{sram-occupancy,dram-occupancy,dram-read-bandwidth,dram-write-bandwidth}.pdf` |
| 25 | 同一入口，同次生成 DT 对应面板 | `differentiation-crosscheck-dt-{sram-occupancy,dram-occupancy,dram-read-bandwidth,dram-write-bandwidth}.pdf` |
| 26 | [backbone/original_themis_hit.py](hybrid_buffer/exp/backbone/original_themis_hit.py)，原始 Themis 的平均与最差端口 SRAM 出队命中率 | `backbone-original-themis-{sndlib,mawi}-sram-hit-rate.pdf` |
| 27 | [themis_selection/plot.py](hybrid_buffer/exp/themis_selection/plot.py)，四组 Themis 参数下的 SNDlib 丢包率 | `themis-selection-<组>-sndlib-loss.pdf` |
| 28 | 同一入口，MAWI 丢包率 | `themis-selection-<组>-mawi-loss.pdf` |
| 29 | 同一入口，64 台服务器 AllToAllv 的最大 CCT，按各消息大小的原始 Themis 归一化 | `themis-selection-<组>-ai64-max-cct.pdf` |
| 30 | [backbone/selected_themis_hit.py](hybrid_buffer/exp/backbone/selected_themis_hit.py)，原始与选定参数 Themis 的最差端口 SRAM 出队命中率 | `backbone-selected-themis-{sndlib,mawi}-sram-hit-rate.pdf` |

## 各图的数据来源

| 图号 | 汇总字段和绘图单位 |
| --- | --- |
| 14、17、27、28 | 直接使用 `bm-summary.csv` 的 `drop_rate`，以百分比显示。图 14 的辅助占用图读取 `peak_sram_buffered_bytes`、`peak_dram_buffered_bytes`、`peak_wcache_bytes`，按十进制 MB 显示。 |
| 15、29 | 读取 AI 表中的 `avg_jct_ns` 和 `max_jct_ns`。图 15 以同组、同消息大小的 BBM 为基准。图 29 以原始 Themis 为基准，对比最大 CCT。两个入口都使用 [AI 汇总工具](../examples/hybrid-buffer/tools/summarize_leaf_spine_ai_workload.py) 的归一化函数。 |
| 16 | 读取 AI 表的 `avg_switch_loss_rate`、`worst_switch_loss_rate`，以百分比显示。 |
| 26、30 | 图 26 的整体命中率直接使用 `bm-summary.csv` 的 `sram_hit_rate`。最差端口命中率由 [VOQ 工具](../examples/hybrid-buffer/tools/voq_hit_rate_summary.py) 的 `read_port_hit_summary` 从 `by-load/<load_label>/voq-hit-rate-summary.csv` 读取和汇总。 |

图 26、30 使用当前仿真器的 Themis 定义。单条记录的端口直接使用表中的 `sram_hit_rate`。同一端口有多个优先级或多个 epoch 时，工具先合并出队计数，再按 `1 - DRAM / SRAM` 计算 Themis 命中率。最差端口取有出队记录的端口中的最小值。旧版 AE 对 Themis 使用 `SRAM / (SRAM + DRAM)`，两版曲线可能不同。

缺少所选实验、同一实验有多行或汇总状态异常时，绘图会报错。请在 `tools/` 重新生成相应的汇总，不需要在 `scripts/` 重建数据或链接原始运行目录。

## 从已有仿真结果生成汇总

### 骨干网

骨干网运行脚本会调用 [process_backbone_summary_data.py](../examples/hybrid-buffer/tools/process_backbone_summary_data.py)。如需手动汇总，针对每个场景分别执行以下命令，将 `scenario` 设置为包含 `data/runs/` 的场景目录。图 26、30 需要原仿真记录了 VOQ 出队计数。

```bash
python3 examples/hybrid-buffer/tools/process_backbone_summary_data.py \
  --results-root "$scenario/data/runs" --output-dir "$scenario/data/summary"
```

### AI 工作负载

```bash
python3 examples/hybrid-buffer/tools/summarize_leaf_spine_ai_workload.py
```

[AI 工作负载汇总工具](../examples/hybrid-buffer/tools/summarize_leaf_spine_ai_workload.py) 默认扫描 `results/leaf-spine-ai-workload/<拓扑>/alltoallv-<场景参数>/<算法>/`，每次运行写入一行。也可将其他实验结果根目录作为第一个参数传入。汇总只读取下列三种 CSV，无需开启 MMU 轨迹。

| 输入 | 检查和汇总方式 | 输出字段 |
| --- | --- | --- |
| `ai-flows-*.csv`、`ai-jct-*.csv` | 每个轮次和通信组必须有完整的有向流集合及唯一的完成记录，按记录统计 JCT，单位为纳秒 | `job_count`、`avg_jct_ns`、`max_jct_ns` |
| `switch-summary-*.csv` | 核对所有 Leaf 和 Spine 的编号，逐台计算 `dropped_pkts / arrived_pkts`，取等权算术平均和最大值，范围为 0–1 | `avg_switch_loss_rate`、`worst_switch_loss_rate` |

默认按拓扑分别写入 `results/leaf-spine-ai-workload/<拓扑>/summary/ai-workload-summary.csv`。用 `--topology-regex` 可只更新匹配的拓扑。显式指定 `--output-dir` 时，工具将所有选中的结果合并为该目录下的一份 CSV。

输入缺失、重复或校验失败时，工具在终端报告原因，将相应行标为 `INVALID` 并留空指标，写出其他结果后返回退出码 1。绘图要求所选拓扑、场景和实际算法名唯一匹配一行且 `status=OK`。

## 图 24、25 · FPGA 与 ns-3 交叉验证

同一次调用读取 `fpga-results/motivation_2/{bbm,dt}/` 与 `ns3-results/motivation/star-sim-motivation-02/{bbm,dt}/`。后者需要 `run.log`、SRAM/DRAM 占用与 DRAM 吞吐记录。入口共生成十张 PDF，论文采用八张，另两张绘制各方法的 DRAM 总带宽。若需要逐点对齐的数据，可追加 `--aux-dir results/differentiation-crosscheck`。端口利用率的 `--figure port-utilization` 选项属于 FPGA 包的图 31。

```bash
python3 -m scripts.hybrid_buffer.exp.differentiation.plot \
  --data-dir fpga-results --ns3-data-dir ns3-results --output-dir figures
```

## 运行脚本测试

```bash
python3 -m unittest discover -s scripts/tests -p 'test_*.py'
python3 -m unittest discover -s examples/hybrid-buffer/tools -p 'test_*.py'
```
