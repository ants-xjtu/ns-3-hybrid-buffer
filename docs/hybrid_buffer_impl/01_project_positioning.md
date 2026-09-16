# 01. 项目定位

## 1. 这组文档解释什么

这个仓库是在标准 ns-3 代码树上扩展 hybrid-buffer 交换机/路由器流量管理模型。当前主线实现不是单独的新模块，而是嵌在 `traffic-control` 模块内部，并由 `examples/hybrid-buffer/` 的一组 helper 和实验入口驱动。

如果从代码职责看，这套系统主要建模：

- 片上 `SRAM` 缓冲。
- 片外 `DRAM/HBM` 缓冲。
- 写入 DRAM 前的 `WCache`。
- 按输出端口和 traffic class 组织的 `VOQ`，包括 unified、hybrid 和 THEMIS 专用实现。
- 基于端口 egress buffer 的 credit 拉式出队。
- 一组 admission / eviction 策略对象。

## 2. 这组文档不解释什么

这组文档不覆盖：

- 旧的 `SBM/BBQ/BBQ2` 代码线。
- 纯 ns-3 标准模块的通用教程。
- 论文层面的完整算法复述。

如果你要看 `SBM_BBQ2` 那条实现分支，应直接阅读 `docs/themis_impl/`。
当前主线的 `themis-sbm-o…-i…` 则是 `TrafficManagerConfig::ThemisVariant::PORTWISE`
变体，属于本组文档范围；它不是旧的 `SBM/BBQ/BBQ2` 代码线。

## 3. 如何阅读

如果你的目标是“先跑起来”，先看 `02_quick_start.md`。

如果你的目标是“找到某个行为在哪段代码里发生”，建议按下面顺序读：

1. `03_code_organization.md`
2. `04_system_architecture.md`
3. `05_tm_config_and_installation.md`
4. `06_traffic_manager.md`
5. `07_voq_subsystem.md`
6. `08_buffer_subsystem.md`
7. `09_output_queue_and_credit.md`
8. `10_admission_and_eviction.md`
9. `11_runtime_paths.md`

如果你的目标是“如何加一个新实验或新 workload”，看完 `12_experiment_framework.md` 和 `14_extensibility.md` 即可。

## 4. 当前主线的核心认识

理解这个仓库时，先记住三个层次：

- `src/traffic-control/model/`
  核心机制层，包含 `TrafficManager`、VOQ、buffer、scheduler、策略对象。
- `src/traffic-control/helper/`
  装配层，把核心对象挂到节点和端口上。
- `examples/hybrid-buffer/`
  实验层，负责拓扑、流量、tracing 和 workload。

后面的章节就是沿着这三层，从“怎么装起来”一路走到“运行时到底发生了什么”。
