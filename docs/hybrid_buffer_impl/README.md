# `ns-3-hybrid-buffer` 实现文档索引

这组文档按“单章单文件”的方式组织，目标是解释当前仓库里 hybrid-buffer 主线实现，而不是给出一份混合所有主题的总览文档。

正文只覆盖当前主线：

- `src/traffic-control/model/`
- `src/traffic-control/helper/`
- `examples/hybrid-buffer/helper/`
- `examples/hybrid-buffer/applications/`
- `examples/hybrid-buffer/` 下的实验入口、场景配置和工具，以及仓库根目录的实验脚本。
- `src/core/` 中的内存接口和联合仿真器，以及 `third-party/ramulator/` 中实际使用的 HBM 实现。

正文不覆盖旧的 `SBM/BBQ/BBQ2` 这条实现线；如果需要阅读那一支，请看 `docs/themis_impl/`。

## 阅读顺序

1. [01_project_positioning.md](01_project_positioning.md)
2. [02_quick_start.md](02_quick_start.md)
3. [03_code_organization.md](03_code_organization.md)
4. [04_system_architecture.md](04_system_architecture.md)
5. [05_tm_config_and_installation.md](05_tm_config_and_installation.md)
6. [06_traffic_manager.md](06_traffic_manager.md)
7. [07_voq_subsystem.md](07_voq_subsystem.md)
8. [08_buffer_subsystem.md](08_buffer_subsystem.md)
9. [09_output_queue_and_credit.md](09_output_queue_and_credit.md)
10. [10_admission_and_eviction.md](10_admission_and_eviction.md)
11. [11_runtime_paths.md](11_runtime_paths.md)
12. [12_experiment_framework.md](12_experiment_framework.md)
13. [13_inputs_outputs_and_validation.md](13_inputs_outputs_and_validation.md)
14. [14_extensibility.md](14_extensibility.md)
15. [15_backbone_workloads.md](15_backbone_workloads.md)
16. [16_ramulator_ns3_integration.md](16_ramulator_ns3_integration.md)

## 文档写法约定

实现章节统一采用同一结构：

- 本章关注的源码文件。
- 关键类、关键状态。
- 关键函数入口。
- 典型执行路径。
- 与上下游模块的边界。

因此，这些文档的重点是“代码在当前仓库里如何工作”，不是单纯的概念总结。

配置默认值以 `TrafficManagerConfig` 构造函数为起点；实际实验还会通过场景 YAML、
命令行参数和 helper 覆盖这些值。策略名称是否可用，应以具体实验入口的解析分支为准。
实现说明以当前编译使用的源码为依据，不采用同目录下的 `.orig` 备份。
