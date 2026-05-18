# 04. 系统架构

本章给出当前主线实现的整体对象图和主数据路径。细节会在后面的源码章节展开。

## 1. 主要源码文件

- `src/traffic-control/model/traffic-manager.*`
- `src/traffic-control/model/virtual-output-queue*`
- `src/traffic-control/model/on-chip-buffer.*`
- `src/traffic-control/model/off-chip-buffer.*`
- `src/traffic-control/model/output-queue-manager.*`
- `src/traffic-control/helper/traffic-manager-helper.*`

## 2. 关键对象关系

先看这张图，它把当前主线里最重要的对象关系压缩在一张图里：

![图 4-1：hybrid-buffer 主架构图](figures/04-system-overview.png)

读图时可以把蓝色块看成控制逻辑，绿色块看成数据驻留点，灰色块看成外围承接组件；主线从 `TrafficControlLayer` 进入 `TrafficManager`，再分流到 VOQ、SRAM/DRAM buffer 和端口侧 `OutputQueueManager`。

从对象持有关系看：

- `TrafficManager` 是总控。
- `VirtualOutputQueueManager` 持有所有 VOQ。
- `OutputQueueManager` 持有每个端口已有的根 `QueueDisc`。
- `OffChipBuffer` 进一步连接：
  - `DramBundle`
  - `DramRequestScheduler`
  - `MemorySystem`

## 3. 主数据路径

上面的结构图对应的就是下面这条运行主线：先 admission，再进入 VOQ 和 buffer，随后由端口 credit 触发 dequeue，最后由 SRAM 或 DRAM 的 read complete 把端口发送推进下去。

从一个包进入交换机到离开交换机，主路径可以压缩成：

1. 包通过 `TrafficControlLayer` 进入 traffic-control 子系统。
2. `TrafficManager::CheckAdmission()` 调用当前 admission policy。
3. 结果分三类：
   - 进入 SRAM。
   - 进入 DRAM/WCache。
   - 直接丢弃。
4. 包进入对应 VOQ。
5. 端口侧 `OutputQueueManager` 根据 egress buffer 发 credit。
6. `TrafficManager::CreditReceived()` 调用该端口的 credit scheduler，从 VOQ 拉包。
7. 拉出的包先进入端口根 `QueueDisc`。
8. 同时从 SRAM 或 DRAM 发起真实读操作。
9. 读完成后，端口 `QueueDisc` / `NetDevice` 继续把包发出去。

## 4. 两类调度

当前实现里至少有两类调度器：

- credit scheduler
  - 每个端口一个。
  - 只在本端口绑定的 VOQ 集合里选包。
- evict scheduler
  - 全局一棵树。
  - 按优先级分层，再在同优先级下轮询多个端口 VOQ。

这两类调度器的目标不同：

- credit scheduler 解决“端口要发什么”。
- evict scheduler 解决“DRAM 路径要迁走什么”。

## 5. 三条 buffer 路径

从 `TrafficManagerConfig::BufferModel` 看，主线支持三种路径：

- `SRAM_ONLY`
- `SRAM_EVICT_DRAM`
- `DRAM_DIRECT`

`THEMIS` 仍落在当前主线架构里，但它会额外在 `TrafficManager` 内部维护 SRAM/HBM 的 rank 索引和 readback 状态机，因此后面会单独解释。
