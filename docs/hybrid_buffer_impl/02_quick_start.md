# 02. Quick Start

本章只解决一个问题：如何把工程构建起来，并运行几个最有代表性的 hybrid-buffer 入口。

## 1. 构建

本分支通过 Git 子模块管理 Ramulator。首次克隆可直接拉取子模块，需已配置
GitHub SSH 访问权限。

```bash
git clone --recurse-submodules --branch nsdi27-artifacts \
  git@github.com:ants-xjtu/BBM-ns3-hybrid-buffer.git
cd BBM-ns3-hybrid-buffer
```

已有仓库在更新或切换分支后，从仓库根目录同步子模块。然后使用 `./ns3` 构建。

```bash
git submodule update --init --recursive -- third-party/ramulator
./ns3 configure --enable-examples --enable-tests
./ns3 build
```

建议第一次构建时同时打开 `examples` 和 `tests`，因为当前 hybrid-buffer 的主要入口都放在 `examples/hybrid-buffer/`。

## 2. 最小示例

最简单的入口是 `examples/hybrid-buffer/hybrid-buffer-example.cc`。它内部直接构造 `hb::StarSimHelper`，打开 tracing，然后运行默认星型实验：

```bash
./ns3 run hybrid-buffer-example
```

如果这条命令能跑通，通常说明：

- `traffic-control` 里的 hybrid-buffer 主实现已经成功编译。
- `StarSimHelper` 能正常安装 queue disc、`TrafficManager` 和 tracing。
- 默认星型场景的数据路径是通的。

## 3. 常规星型实验

一个更接近真实实验的入口是 `examples/hybrid-buffer/star-sim-basic-tests/star-sim-basic-01.cc`：

```bash
./ns3 run star-sim-basic-01 -- --SelfTest=0 --bm=dt
```

`star-sim-basic-01` 的源码默认值是 6 个 host、`SimName=star-sim-test-01`、
`bm=dt`，而 `SelfTest` 默认关闭。上面的 `--` 把参数传给 ns-3 程序本身；批处理脚本
会另外传入 `--OutputDir` 和对应的拓扑 YAML。

这类程序一般会：

1. 解析 `--bm`、`--SimName`、`--TopologyYaml`、`--OutputDir` 等参数。
2. 选择 `bufferModel`、`bmPolicy` 和 `admissionPolicy`。
3. 通过 `StarSimHelper` 生成拓扑和流量。
4. 安装 `TrafficManager`、queue disc 和 tracing。

常用脚本包括：

```bash
./run-star-sim-basic.sh
./run-motivation.sh
```

## 4. leaf-spine AI workload

更完整的多交换机场景入口位于 `examples/hybrid-buffer/leaf-spine-ai-workload/`：

```bash
./ns3 run hybrid-buffer-test-leaf-spine-ai-workload -- --SelfTest=0 --Workload=alltoallv --bm=dt-sram --NumRounds=1 --StopTimeMs=1000
```

该入口的 `SelfTest` 默认开启，因此运行仿真时必须显式传入 `--SelfTest=0`。源码默认
使用 `topology400GLeafSpine8x16x8.yaml`、`alltoallv`、`NumRounds=1`、150 MiB
逻辑消息和 1000 ms 停止时间；`EnableTracing` 与详细 drop tracing 默认关闭，但
RDMA FCT、AI JCT 和 switch summary 仍会生成。

这个入口会额外处理：

- leaf-spine 拓扑 YAML。
- group mode 到分组矩阵的展开。
- AI workload 场景生成。
- RDMA FCT 和 AI JCT 输出。

常用批处理脚本：

```bash
./run-leaf-spine-ai-workload-8x16x8-400g.sh
./run-leaf-spine-ai-workload-16x8x16-400g.sh
```

两个脚本默认只运行 `dt-sram`，默认 group mode 均为
`leaf-balanced16 leaf-balanced32 leaf-balanced64 leaf-balanced128`，结果写入
`results/leaf-spine-ai-workload/<topology>/`。单交换机脚本默认运行三个
`star-sim-basic-*` 程序，结果写入 `results/star-sim-basic/`；`run-motivation.sh`
默认运行四个 motivation 程序，结果写入 `results/star-sim-motivation/`。

## 5. 常用目录

上手时先记住：

- `src/traffic-control/`
  核心实现。
- `examples/hybrid-buffer/`
  实验入口和 helper。
- `examples/hybrid-buffer/tools/`
  traffic matrix、relative UDP 和统计脚本。

论文绘图脚本位于 `BBM-Artifact` 主仓库的 `scripts/` 目录。请从主仓库根目录
按 `scripts/README-ns3.md` 的说明运行。

如果跑通了这里的命令，下一步应读 `03_code_organization.md` 和 `04_system_architecture.md`。
