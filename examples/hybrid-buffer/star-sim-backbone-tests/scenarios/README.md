# Backbone HBM 时序配置

新增的两套配置均为 32 通道，Ramulator `rate: 2000` 对应
`tCK = 1000 ps`；配套拓扑的 `dramClockPeriodPs: 1000` 同步外部 tick 时间。

| 时序 | HBM 文件 | 配套拓扑 |
|---|---|---|
| AU50 | `hbmStar32ChAu50.yaml` | `topologyBackBoneStar128x50GAu50.yaml` |
| gem5 周期数映射 | `hbmStar32ChGem5.yaml` | `topologyBackBoneStar128x50GGem5.yaml` |

AU50 与 motivation 使用相同的时序周期数，但 backbone 始终按 1 ns/CK 运行：基于
`docs/AU50_XCU50_HBM2_Timing_Parameters.md`，指定 `nRTW=30`、`nBL=2`、
`nWR=13`，保留 `nCCDS=2`、`nCCDL=4`，不设置 XP。
因此 `nRTW=30` 对应 30 ns，`nREFI=3120` 对应 3120 ns；
这些是 AU50 周期数在 1 ns 下的映射，不保持 AU50 原始 1.25 ns 时钟下的绝对时间。

Gem5 根据 `docs/gem5_HBM2_Timing_Parameters.md`，先将原始 ns 参数除以
原始 1 ns 时钟得到周期数，再以 1 ns/CK 运行。例如 `nRTW=18`
对应 18 ns，`nREFI=3900` 对应 3900 ns。`nRC=42` 来自 RAS + RP，
`nCCDS=2` 来自 burst 占用时间；表中未给出的单 bank 刷新参数沿用原
HBM_2Gbps 值，当前 HBMRefresh 使用全 bank 刷新，不使用这些参数。
XP/XS/CS/AAD 没有独立配置字段。

这套 gem5 配置是时序数值映射，仍使用本项目的 HBM 控制器和地址映射。
尤其 `nRTW` 在本实现中直接约束 RD 到 WR 命令间隔，WTR 约束还会加上
CWL 和 burst 周期，ACT 到 RD/WR 会在 RCD 上加一个周期；不能据此声称
与 gem5 的完整控制器行为等价。

两套配置保留原 backbone 的容量、通道数、调度器和地址映射。
32 通道的理想带宽为 512 GB/s；原有默认配置及 16 通道文件保持原样。

从仓库根目录运行，使用已有的拓扑选项选择配置：

```bash
./run-star-sim-backbone-traffic-matrix.sh --topology-yaml examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50GAu50.yaml
./run-star-sim-backbone-traffic-matrix.sh --topology-yaml examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50GGem5.yaml
```

PCAP 脚本 `run-star-sim-backbone-pcap-trace.sh` 同样接受 `--topology-yaml`。
直接运行单个场景时使用 `--TopologyYaml=<上述拓扑路径>`。

## 验证

以下两条命令均已成功完成 BBM 冒烟仿真：

```bash
./ns3 run star-sim-backbone-matrix -- --MatrixFile=examples/hybrid-buffer/backbone-tests/matrix-sample-valid-4x4.txt --TopologyYaml=examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50GAu50.yaml --bm=bbm --DrainGuardUs=100 --EnableTracing=0 --OutputDir=results/backbone-au50-timing-smoke
./ns3 run star-sim-backbone-matrix -- --MatrixFile=examples/hybrid-buffer/backbone-tests/matrix-sample-valid-4x4.txt --TopologyYaml=examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50GGem5.yaml --bm=bbm --DrainGuardUs=100 --EnableTracing=0 --OutputDir=results/backbone-gem5-timing-smoke
```
