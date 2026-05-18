# 14. 扩展点

本章总结如果你继续开发这套系统，通常应该从哪里入手，以及哪些边界最好不要打破。

## 1. 新增一个 buffer management policy

最小改动面通常在三处：

1. `src/traffic-control/model/`
   - 新增 admission / eviction 实现。
2. `src/traffic-control/helper/traffic-manager-helper.cc`
   - 在 `Setup()` 中把 `BufferManagerPolicy` 映射到新的 TypeId。
3. 实验入口
   - 把新的 `--bm` 字符串映射到相应的 `TrafficManagerConfig`。

建议保持的边界是：

- policy 只做决策。
- `TrafficManager` 负责资源操作和状态收尾。
- buffer 对象负责读写回调和资源记账。

## 2. 新增一种 VOQ 行为

如果现有：

- `UnifiedVirtualOutputQueue`
- `HybridVirtualOutputQueue`
- `ThemisVirtualOutputQueue`

都不合适，可以新增 `VirtualOutputQueue` 子类。

最小需要实现：

- `DoEnqueue()`
- `DoDequeue()`
- `DoEvict()`
- `CheckConfig()`

然后在 `TrafficManagerHelper::Install()` 里把它接到合适的 `bufferModel` / `bmPolicy` 分支。

建议不要绕过基类 public 接口，原因是：

- 统计更新。
- `MoveItemToDram()` / `MoveItemToSram()`。
- trace 触发。

这些都在基类里统一维护。

## 3. 新增一种 off-chip / readback 行为

如果要改 DRAM 路径，优先看：

- `OffChipBuffer::Write()`
- `OffChipBuffer::Read()`
- `OffChipBuffer::RequestDone()`
- `TrafficManager::ReadComplete()`
- Themis 的 `StartThemisBundleReadback()` / `OnThemisBundleReadComplete()`

这类修改最容易破坏的是 callback 链。如果改动后：

- `ReadComplete()` 不再被调用
- bundle 没有及时释放
- WCache slot 没有及时回收

系统就会出现“VOQ 有包但端口不再前进”之类的问题。

## 4. 新增实验或 workload

优先复用：

- `SimHelper`
- `StarSimBase`
- `LeafSpineSimHelper`
- `applications/` 中的 scenario/helper

推荐方式是：

1. 在 helper 层定义新的拓扑/流量装配方式。
2. 在 application 层定义新的 workload 输入或展开逻辑。
3. 在 `examples/hybrid-buffer/*` 增加一个薄入口程序，只负责参数解析和调用 helper。

不建议把新的实验逻辑直接写进 `TrafficManager` 或 VOQ。

## 5. 最容易踩坑的边界

### 5.1 policy 与 manager

不要让 policy 直接分配 SRAM / DRAM 资源。否则很容易把“决策”和“执行”缠在一起。

### 5.2 VOQ 与 buffer

VOQ 只应负责：

- 队列顺序。
- SRAM/DRAM 驻留统计。
- eviction 前后的 item 组织。

VOQ 不应自己去操作 `MemorySystem`。

### 5.3 helper 与模型

helper 层只应负责：

- 装拓扑。
- 安装对象。
- 生成流量。
- 开 tracing。

不要把新的 buffer management 逻辑写进 `StarSimHelper` 或 `LeafSpineSimHelper`。

## 6. 扩展时的推荐阅读顺序

如果你要扩展：

- policy：先看 `05`、`06`、`10`
- VOQ：先看 `05`、`07`、`11`
- DRAM 路径：先看 `06`、`08`、`11`
- 实验框架：先看 `02`、`12`、`13`

这样能尽量减少“改错层”的风险。
