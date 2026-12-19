# Motivation 场景配置

本目录的 YAML 文件只保存星型拓扑、链路、TrafficManager 和 HBM 参数。每个
motivation 程序中的流量方向、发送端数量、接收端数量以及发送起止时间仍由对应的
C++ 文件配置；脚本负责选择程序、拓扑配置、缓冲策略和结果目录。

## 文件

`topologyMotivation01.yaml` 到 `topologyMotivation04.yaml` 分别对应四个 motivation
程序。它们都使用 100 Gbps 的主机到交换机和交换机到主机双向链路、1 µs 链路时延、
8192 字节（8 KiB）MTU，以及 8 通道 AU50 HBM 配置 `hbmStar8Ch.yaml`。
HBM 数据速率为 1600 MT/s，每周期 1.25 ns。Ramulator 根据
`nCL + nBL + 2 - nCWL` 推导读转写间隔，当前为 19 个周期（23.75 ns）。
`dramConfigPath` 相对于拓扑 YAML 所在目录解析，无需在仓库根目录放置 HBM 文件。

TrafficManager 配置为：8 个 traffic class，
256 字节 SRAM 单元和 8192 个单元，8192 字节 DRAM 单元和 262144 个单元，32 字节
DRAM 原子操作，1250 ps DRAM 时钟，1024 字节 wcache 单元和 128 个单元（共 128 KiB），32768
字节 egress buffer。YAML 不设置 `hostQueueDiscBytes`，使用加载器默认值
64 MiB（67108864 字节），作用于每个主机的发送队列。未设置 `maxVOQSize`，因此
继续使用程序原来的 0（不额外限制 VOQ）语义。DRAM 的 8 channel 与 1024 字节
wcache 单元满足 `dramChannelNum * wcacheChunkSize == dramBufferSize`。

## 当前流量配置

四个场景都没有背景流量，仿真时间为 1 ms；每条发送链路都是 100 Gbps，通过多个
100 Gbps 发送端叠加形成目标突发速率：

| 场景 | 流量 | 启动时间 | 结束时间 |
| --- | --- | ---: | ---: |
| 01 | 4 组，每组 2×100 Gbps → 100 Gbps（聚合 200 Gbps） | 0 µs | 50 µs |
| 02 | 5×100 Gbps → 100 Gbps（聚合 500 Gbps） | 0 µs | 50 µs |
| 02 | 3×100 Gbps → 100 Gbps（聚合 300 Gbps） | 0 µs | 100 µs |
| 03 | 3 组，每组 2×100 Gbps → 100 Gbps（聚合 200 Gbps） | 0 µs | 120 µs |
| 04 | 2 组，每组 4×100 Gbps → 100 Gbps（聚合 400 Gbps） | 0 µs | 40 µs |

每个发送端只发送一个突发窗口，使用 `AddFlow()` 显式指定启动和结束时间，
不传 ON/OFF 参数。底层使用现有默认值（ON 为 1000 秒、OFF 为 0），
在窗口内持续发送，到结束时间停止，不再重复突发。
首包在启动后经过一个发包间隔发出；应用停止后，网络中的包仍可继续排队和传输，
仿真持续到 1 ms。

## 运行时选择

`run-motivation.sh` 支持以下命令行参数：

| 参数 | 作用 | 对应环境变量 |
| --- | --- | --- |
| `--programs LIST` | 选择场景，默认四个全部运行 | `PROGRAMS` |
| `--bms LIST` | 选择策略，默认使用各场景的策略列表 | `BMS` |
| `--max-parallel N` 或 `--parallel N` | 仿真并发数，默认 24 | `MAX_PARALLEL` |
| `--topology-yaml FILE` | 为所有选中场景指定同一拓扑配置 | `TOPOLOGY_YAML` |
| `--summary` | 仿真后绘制同一场景下不同 BM 的对比图 | — |
| `--post-process` | 仿真后绘制每个 BM 的详细图 | — |
| `--post-progress` | `--post-process` 的兼容写法 | — |
| `--plot-only` | 跳过构建和仿真，仅处理已有结果 | — |
| `--bin-us N` | 绘图时间分辨率，单位 µs，默认 1 | — |
| `--results-root DIR` | 指定结果根目录，用于运行或读取已有结果 | — |
| `-h` / `--help` | 显示帮助，不构建或运行 | — |

参数支持 `--参数 值` 和 `--参数=值` 两种形式，多个场景或策略用空格分隔并加引号。
优先级为命令行参数 > 环境变量 > 默认值。未指定拓扑时，各程序使用自己对应的
`topologyMotivation0N.yaml`。并发数只控制仿真，不控制编译。
结果保存到 `results/star-sim-motivation/<程序名>/<策略名>/`。

从仓库根目录运行，例如：

```bash
./run-motivation.sh --help
./run-motivation.sh --programs star-sim-motivation-01 --bms "dt bbm" --max-parallel 2
./run-motivation.sh --bms="dt bbm" --max-parallel=4
```

## 绘图

默认只执行仿真，显式指定绘图选项后才绘图。对比图按场景分别绘制，不混合不同场景。

运行场景一，比较 DT 和 BBM，完成后生成对比图和每个 BM 的详细图：

```bash
./run-motivation.sh --programs star-sim-motivation-01 --bms "dt bbm" \
  --max-parallel 2 --summary --post-process
```

仅处理已有结果，不重新构建或运行仿真：

```bash
./run-motivation.sh --programs star-sim-motivation-01 --bms "dt bbm" \
  --plot-only --summary --post-progress --bin-us 1
```

读取其他目录的结果时，加上 `--results-root /path/to/results`。该目录下面应为
`<程序名>/<BM>/` 的目录结构。`--plot-only` 必须同时指定 `--summary` 或
`--post-process`。`--bms` 仍用于选择要比较或处理的 BM；缺失结果会给出警告，
没有可用数据时返回失败。仿真失败时不执行后续绘图。

输出目录（相对于结果根目录）：

- `<程序名>/plots/summary/`：跨 BM 的 SRAM、DRAM、写缓存占用、缓存读写吞吐量，
  以及各端口/TC 的 VOQ 字节数和包数对比，含 PNG、PDF 和整理后的 CSV。
- `<程序名>/<BM>/plots/single-switch-buffer/`：复用 `plot_single_switch_buffer.py`
  生成每个 BM 的缓存、吞吐量、丢包以及 VOQ 详细图，含 PNG、PDF 和 CSV。
- `<程序名>/summary.log` 和 `<程序名>/<BM>/post-process.log`：绘图日志。

缓存占用使用分配单元实际占用字节数；VOQ 长度使用缓冲报文字节数/包数，两者
可能因分配单元取整而不同。图中的内存带宽为缓存读写吞吐量，单位 Gbps，
不是出口链路吞吐量；详细 VOQ 图中的入队/出队带宽为现有工具从队列变化估计的值。
summary 的占用/VOQ 曲线取每个时间箱内的最后状态，不是箱内峰值；带宽按
`start/end` 区间覆盖时间加权，空闲区间按 0 处理，缺失数据留空。图覆盖已有
记录的时间范围。详细图的内存平均带宽按记录区间的持续时间加权。

环境变量用法继续支持，例如：

```bash
TOPOLOGY_YAML=examples/hybrid-buffer/star-sim-motivation-tests/scenarios/topologyMotivation01.yaml \
  PROGRAMS=star-sim-motivation-01 BMS="dt bbm" ./run-motivation.sh
```

直接运行程序时也会默认加载对应 YAML，可用 `--TopologyYaml` 覆盖。
`--nHost` 默认不指定；显式指定时必须与 YAML 的 `numHosts` 一致。
场景 01、02、04 至少需要 16 个主机，场景 03 至少需要 14 个主机，
所有场景均需要 8 个 traffic class，以容纳现有源节点编号和 TC7 队列。

从仓库根目录运行配置检查（不执行仿真）：

```bash
./ns3 run star-sim-motivation-01 -- --SelfTest=1
python3 -m unittest discover -s examples/hybrid-buffer/star-sim-motivation-tests/tests -p 'test_*.py'
```
