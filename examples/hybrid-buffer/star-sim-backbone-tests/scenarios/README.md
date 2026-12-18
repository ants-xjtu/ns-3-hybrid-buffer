# Backbone HBM 时序配置

SNDlib BRAIN 流量矩阵和 MAWI PCAP 回放共用
[`topologyBackBoneStar128x50G.yaml`](topologyBackBoneStar128x50G.yaml)。
该拓扑加载同目录的 [`hbmStar32Ch.yaml`](hbmStar32Ch.yaml)，使用 Ramulator
的 `HBM_2Gbps` 预设。每台交换机有 32 个通道，总容量为 8 GiB。

Ramulator 和 ns-3 的时钟周期均为 1 ns。读转写间隔由 Ramulator 根据
`nCL + nBL + 2 - nCWL` 推导，当前为 4 个周期（4 ns）。
Leaf-Spine AI 的 [`hbm8GB32ch.yaml`](../../leaf-spine-ai-workload/scenarios/hbm8GB32ch.yaml)
使用相同的时序预设。

从仓库根目录直接运行矩阵示例时，用 `--TopologyYaml` 指定脚本使用的拓扑。

```bash
./ns3 run star-sim-backbone-matrix -- \
  --MatrixFile=examples/hybrid-buffer/backbone-tests/matrix-sample-valid-4x4.txt \
  --TopologyYaml=examples/hybrid-buffer/star-sim-backbone-tests/scenarios/topologyBackBoneStar128x50G.yaml \
  --bm=bbm --DrainGuardUs=100 --EnableTracing=0 --OutputDir=results/backbone-hbm-smoke
```
