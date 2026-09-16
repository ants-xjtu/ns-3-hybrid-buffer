# 03. 源码组织

本章只讲代码如何组织，不展开算法细节。

## 1. 核心实现目录

当前主线集中在两个目录：

- `src/traffic-control/model/`
- `src/traffic-control/helper/`

其中 `src/traffic-control/CMakeLists.txt` 直接把 hybrid-buffer 相关对象编进 `traffic-control` 库，包括：

- `traffic-manager.*`
- `traffic-manager-config.*`
- `on-chip-buffer.*`
- `off-chip-buffer.*`
- `dram-bundle.*`
- `virtual-output-queue*`
- `unified-virtual-output-queue.*`
- `hybrid-virtual-output-queue.*`
- `themis-virtual-output-queue.*`、`themis-fifo-queue.*`
- `output-queue-manager.*`
- `output-queue-disc.*`
- `credit-scheduler.*`
- `dram-scheduler.*`
- `admission-control.*` 以及各策略的 `*-admission-control.*`
- `eviction-control.*` 以及各策略的 `*-eviction-control.*`
- `proactive-eviction-threshold.*`
- `pifo-queue.*`

这说明 hybrid-buffer 在工程里不是一个外置插件，而是 `traffic-control` 的一组扩展类型。

## 2. 装配层目录

`src/traffic-control/helper/traffic-manager-helper.*` 负责把这些模型对象真正装到节点上。

这一层的职责包括：

- 根据 `TrafficManagerConfig` 选对象类型。
- 创建 `TrafficManager`、buffer、scheduler、VOQ manager、策略对象。
- 将 `OutputQueueManager` 与节点现有的根 `QueueDisc` 连接起来。

它是“模型层”和“实验层”的边界。

## 3. 实验 helper 目录

`examples/hybrid-buffer/helper/` 是实验装配层，主要对象包括：

- `sim-helper.*`
- `star-sim-base.*`
- `multi-node-base.*`
- `star-sim-helper.*`
- `matrix-star-sim-helper.*`
- `leaf-spine-sim-helper.*`
- `ai-workload-star-sim-helper.*`
- `relative-port-udp-star-sim-helper.*`、`fullmesh-star-sim-helper.*`
- `star-sim-cdf-helper.*` 及 symmetric/asymmetric 派生 helper
- `topology-config.*`、`topology-star-config.cc`、`topology-leaf-spine-config.cc`

这些 helper 的共同特点是：

- 负责拓扑和应用层面的问题。
- 复用核心 `TrafficManager` 实现，不重新发明算法。

## 4. 应用和场景目录

`examples/hybrid-buffer/applications/` 负责“把 workload 描述变成 ns-3 application”：

- `traffic-matrix-scenario.*`
- `traffic-matrix-app-helper.*`
- `matrix-udp-application.*`
- `incremental-udp-application.*`
- `ai-workload-scenario.*`
- `ai-workload-helper.*`
- `ai-workload-scheduler.*`
- `ai-workload-generator.*`
- `ai-workload-tracker.*`
- `relative-port-traffic-loader.*`
- `fullmesh-application.*`、`fullmesh-helper.*`

这里的对象不是 MMU/VOQ/buffer 的实现，而是实验输入的展开器。

## 5. 实验入口目录

`examples/hybrid-buffer/` 下的子目录对应不同实验族：

- `star-sim-basic-tests/`
- `star-sim-backbone-tests/`
- `star-sim-cdf-tests/`
- `star-sim-motivation-tests/`
- `leaf-spine-basic-tests/`
- `leaf-spine-ai-workload/`
- `backbone-tests/`

这些 `*.cc` 文件通常只负责：

- 定义命令行参数。
- 选择拓扑与 workload。
- 选择 `bm`。
- 调用 helper 执行仿真。

## 6. 后续章节映射

后续实现章节将按下列边界展开：

- `04_system_architecture.md`
  全局对象关系和主数据路径。
- `05_tm_config_and_installation.md`
  `TrafficManagerConfig` + `TrafficManagerHelper`。
- `06-10`
  模型核心实现。
- `12_experiment_framework.md`
  实验 helper 和场景装配。
