# 13. 输入、输出与验证

本章总结当前主线实验通常从哪里读配置、会输出什么文件，以及如何做最基本的验证。

## 1. 输入类型

先用一张图把“输入从哪里来、结果往哪里去”串起来：

```mermaid
flowchart LR
    I["命令行参数<br/>bm / SimName / OutputDir / TopologyYaml<br/>SelfTest / Workload / GroupMode"]
    Y["YAML<br/>star / leaf-spine / backbone topology<br/>同目录 hbm*.yaml"]
    W["workload / traffic matrix<br/>scenario/config 或矩阵文本"]
    H["SimHelper / StarSimHelper / LeafSpineSimHelper<br/>TrafficManagerConfig"]
    M["TrafficManager / VOQ<br/>OnChipBuffer / OffChipBuffer"]
    O["条件输出与 tracing<br/>flow-monitor XML<br/>分目录 CSV / switch-summary<br/>RDMA FCT / AI JCT"]
    I --> H
    Y --> H
    W --> H
    H --> M --> O
```

这张图从左到右分别对应配置入口、实验/helper 消费层、核心模型层和结果文件。读这一章时可以把它当成索引：命令行、YAML 和 workload 文件先进入 helper 与 `TrafficManagerConfig`，随后运行时 trace 和 summary 再被整理成 XML、CSV 和 workload 级报告。Flow monitor、drop CSV 和 per-MMU tracing 都受各入口的开关控制。

## 1.1 命令行参数

各个实验入口通常都用 `CommandLine` 暴露参数，例如：

- `--bm`
- `--SimName`
- `--OutputDir`
- `--TopologyYaml`
- `--SelfTest`
- `--Workload`
- `--GroupMode`
- `--NumRounds`
- `--StopTimeMs`

这些参数一般会被映射到两类对象：

- 实验 helper 的拓扑和流量配置。
- `TrafficManagerConfig` 的 buffer / policy 配置。

## 1.2 YAML

当前仓库广泛使用 YAML 作为拓扑或 HBM 配置输入，例如：

- `examples/hybrid-buffer/star-sim-basic-tests/scenarios/*.yaml`
- `examples/hybrid-buffer/leaf-spine-ai-workload/scenarios/*.yaml`
- `examples/hybrid-buffer/star-sim-backbone-tests/scenarios/*.yaml`

拓扑 YAML 中的 `dramConfigPath` 通常是相对该 YAML 的同目录 HBM 文件，例如
`hbmStar16Ch.yaml`、`hbmStar32Ch.yaml` 和 `hbm8GB32ch.yaml`；第三方 Ramulator 的
独立配置位于 `third-party/ramulator/switch_HBM_config.yaml`。

它们负责描述：

- 拓扑规模。
- 链路速率和时延。
- HBM / DRAM 参数。

## 1.3 workload 描述文件

除了命令行和 YAML，`backbone-tests` 还引入了 traffic matrix 文本文件。AI workload 路径则会从更高层的 scenario/config 对象生成通信矩阵。

## 2. 输出类型

## 2.1 Flow Monitor

`SimHelper::Finish()` 在启用 flow monitor 时生成：

- `flow-monitor/flow-monitor-<SimName>.xml`（设置 `OutputDir` 时）

`SimHelper` 默认打开 flow monitor，但 AI workload 入口显式关闭它，因此 AI workload
不会产生这个 XML。

## 2.2 tracing CSV

当前 helper 层会生成多类 CSV，按文件名前缀自动归类到输出子目录。例如：

- `sram-*`
- `wcache-*`
- `hbm-*`
- `port-throughput-*`
- `mmu-stats-*`
- `voq-stats-*`
- `packet-read-latency-*`
- `drop-events-*`
- `drop-stats-*`

设置 `OutputDir` 后，当前前缀到子目录的主要映射是：`sram-*` → `sram/`，
`wcache-*` → `wbuffer/`，`hbm-*` → `hbm/`，`dram-*` → `dram/`，
`port-throughput-*` → `port/`，`mmu-stats-*` → `mmu/`，`rdma-fct-*` → `rdma/`，
`drop-*` → `drop/`，`flow-monitor-*` → `flow-monitor/`，`voq-stats-*` 和
`packet-read-latency-*` → `stats/`。未匹配的前缀写在 `OutputDir` 根目录。

因此，真正分析某个实验时，通常要同时看（如果对应开关开启）：

- flow-monitor XML
- MMU/VOQ/port 的 CSV

## 2.3 AI workload 特有输出

AI workload 入口固定生成 workload 级结果，并总是生成 switch summary：

- `OutputDir/rdma/rdma-fct-<SimName>.csv`（未设置 `OutputDir` 时在当前目录）
- `switch-summary-<SimName>.csv`（未设置 `OutputDir` 时在当前目录）
- `ai-jct-<SimName>.csv`（默认在当前目录；使用 `JctOutputFile` 可指定路径）

`EnableTracing=1` 才会额外打开 per-MMU tracing；`EnableDropTracing=1` 才会生成详细
drop CSV。上述 workload 级输出比普通 flow monitor 更贴近 workload 级性能。

## 3. 常用脚本

当前仓库提供了多组分析和批处理脚本：

- 根目录
  - `run-star-sim-basic.sh`
  - `run-motivation.sh`
  - `run-leaf-spine-ai-workload-*.sh`
- `examples/hybrid-buffer/tools/`
  - traffic matrix 生成与转换
  - relative UDP pipeline
  - 各类 summary / plot 脚本

论文绘图和 FPGA 交叉验证脚本由 `BBM-Artifact` 主仓库维护。若沿用仿真器的
默认结果目录，从主仓库根目录运行纯 ns-3 绘图脚本时请指定 `--data-dir ns3/results`。
各图的数据要求和命令见主仓库的 `scripts/README-ns3.md`。

这些脚本不改变核心实现，但会显著影响“你如何复现实验”和“你如何消费输出文件”。

## 4. 测试与验证

## 4.1 构建级验证

最基本的验证仍然是：

```bash
./ns3 configure --enable-examples --enable-tests
./ns3 build
```

## 4.2 单实验验证

至少应能跑通：

```bash
./ns3 run hybrid-buffer-example
./ns3 run star-sim-basic-01 -- --SelfTest=0 --bm=dt
./ns3 run hybrid-buffer-test-leaf-spine-ai-workload -- --SelfTest=0 --Workload=alltoallv --bm=dt-sram --NumRounds=1 --StopTimeMs=1000
```

## 4.3 策略/模块测试

`src/traffic-control/test/` 下已有若干测试源：

- `dt-control-test-suite.cc`
- `bandwidth-aware-control-test-suite.cc`
- `occamy-admission-control-test-suite.cc`
- `pushout-control-test-suite.cc`
- `themis-control-test-suite.cc`
- `tc-flow-control-test-suite.cc`

这些测试更适合验证策略和控制逻辑，而不是完整实验工作流。

## 4.4 场景级脚本验证

如果要做更真实的回归，应至少跑一个批处理脚本，例如：

```bash
./run-star-sim-basic.sh
./run-leaf-spine-ai-workload-8x16x8-400g.sh
```

## 5. 观察结果时的最小检查表

当你在调一个实验时，至少要同时看：

- 对启用了 flow monitor 的场景，检查 flow monitor XML 是否生成；AI workload 默认关闭它。
- `drop-events-*` / `drop-stats-*` 是否异常增大。
- SRAM / WCache / DRAM 使用是否符合预期。
- VOQ stats 和 port throughput 是否匹配。
- 如果是 AI workload，`rdma-fct-*`、`switch-summary-*` 和 `ai-jct-*` 是否生成。
