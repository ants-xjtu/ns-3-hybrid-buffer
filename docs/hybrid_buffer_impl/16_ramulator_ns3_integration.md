# 16. Ramulator 与 ns-3：tick 和离散事件的对齐算法

本章重点解释：ns-3 一次跳到下一个事件，Ramulator 一次推进一个 DRAM 周期，两者怎样
既保持因果顺序，又避免为每个周期创建 ns-3 事件。接口只作必要说明；包、bundle 和
WCache 的详细生命周期见 [第 08 章](08_buffer_subsystem.md)。

当前实现的核心是：**先查看下一事件，在事件仍留在队列时推进内存；每个 tick 后重新
查看队首；最后才取出并执行真正最早的事件。**

## 1. 代码入口与最小接口

| 组件 | 源码入口 | 本章关注点 |
| --- | --- | --- |
| 单内存联合仿真器 | [switch-simulator-impl.cc](../../src/core/model/switch-simulator-impl.cc) | `ProcessOneEvent()`、`PreEventHook()` |
| 多内存联合仿真器 | [multi-node-simulator-impl.cc](../../src/core/model/multi-node-simulator-impl.cc) | 一个事件队列与多个内存实例锁步推进 |
| 内存适配器 | [memory-system.cc](../../src/core/model/memory-system.cc) | `Tick()`、`GetCurrentTime()`、`Send()`、`RequestFinished()` |
| 事件队列 | [scheduler.h](../../src/core/model/scheduler.h)、[map-scheduler.cc](../../src/core/model/map-scheduler.cc) | 按时间和 uid 排序，查看和移除队首 |
| 请求调度器 | [dram-scheduler.cc](../../src/traffic-control/model/dram-scheduler.cc) | 哪些读写请求可以投递，以及背压重试 |
| Ramulator 内存系统 | [HBM_system.cpp](../../third-party/ramulator/src/memory_system/impl/HBM_system.cpp) | 一次 tick 的底层推进 |
| HBM 控制器 | [hbm_controller.cpp](../../third-party/ramulator/src/dram_controller/impl/hbm_controller.cpp) | 命令选择、完成通知和刷新 |

`TrafficManagerHelper::Install()` 创建并连接 `OffChipBuffer`、`DramRequestScheduler`、
`MemorySystem` 和每通道的 `TxnQueue` 容量镜像。`MemorySystem::DoInitialize()` 读取
HBM YAML，用 Ramulator factory 创建并连接 frontend 与 memory system。
二者在同一进程中通过 C++ 调用和回调衔接，没有 IPC。

只需记住四个接口契约：

- `MemorySystem::Send()`：将一个 chunk 拆为原子事务批次；通道空槽不足则返回 false，
  上层保留请求等待重试。返回 true 只表示投递成功，不表示读写完成。
- `MemorySystem::Tick()`：只调用 Ramulator 的 `tick()`，不改变 `Simulator::Now()`。
- `MemorySystem::GetCurrentTime()`：返回 `Ramulator.get_clk() * ClockPeriod`。
- 完成/容量释放 callback：把完成处理或发送重试安排回 ns-3 事件队列，见第 4 节。

```mermaid
flowchart LR
    E["ns-3 事件队列"] --> P["ProcessOneEvent<br/>先 Peek，后 Remove"]
    P --> H["PreEventHook<br/>推进内存，重查队首"]
    H --> T["MemorySystem::Tick<br/>Ramulator 前进一个周期"]
    T --> C["完成 / 容量释放 callback"]
    C -->|按内存时间投递事件| E
    P --> N["更新 ns-3 当前时间<br/>执行事件"]
```

## 2. 两套时间：对齐不等于时刻相等

令：

- `n`：ns-3 当前事件时间，即 `Simulator::Now()`。
- `m`：Ramulator 已推进到的时间，即 `GetCurrentTime()`。
- `T`：一个 DRAM 周期，即 `ClockPeriod`。
- `a`：当前允许内存推进到的上限，初始为下一 ns-3 事件时间。

ns-3 事件可以落在任意可表示的时间点，Ramulator 的时间只能落在 `0,T,2T,…`。
对已挂接且正常初始化的内存实例，正常处理完一个事件后应满足：

```text
m <= n < m + T
```

例如 `T=1 ns`，事件发生在 `3.4 ns`，内存只需推进到 `3 ns`，不能为了“追平”而先
执行 `4 ns` 的 tick。否则可能提前产生本应在未来发生的内存完成。

这里用 ns-3 的 `Time` 和整数 `GetTimeStep()` 比较时间，没有用浮点数累计周期。
`dramClockPeriodPs` 经 topology helper 转为 `PicoSeconds`；配置的周期必须能以当前
时间精度表示为正值。算法假定时钟从 0 开始、实例没有被其他调用者额外推进。

还要区分两个执行阶段：

| 阶段 | 时间关系 | 谁在推进 |
| --- | --- | --- |
| 正常 ns-3 事件执行阶段 | 内存停在不晚于当前事件的最后一个完整周期 | ns-3 更新 `n` 并执行事件 |
| `PreEventHook()` 内部 | `n` 暂不改变，内存可前进到 `n` 之后、下一事件之前 | 直接调用 Ramulator tick |

所以不能声称“任何时刻 `m` 都等于 `n`”，也不能把 hook 内部短暂的 `m > n` 当成错误。
它正是 callback 需要通过时间差投递回 ns-3 的原因。

## 3. 单实例算法：查看、推进、重查、再取出

### 3.1 为什么先 `PeekNext()`，后 `RemoveNext()`

`SwitchSimulatorImpl::ProcessOneEvent()` 的实际结构是：

```text
ProcessOneEvent():
    candidate = events.PeekNext()
    PreEventHook(candidate)
    actual = events.RemoveNext()   // 不保证还是 candidate
    assert actual.time >= currentTime
    currentTime = actual.time
    currentContext = actual.context
    currentUid = actual.uid
    actual.Invoke()
    导入跨线程等待事件
```

第一个 `PeekNext()` 只提供推进上限，不承诺下一个执行的仍是这个事件。假设最初看到
网络事件 `E=10 ns`，tick 到 `4 ns` 时 DRAM 完成了一个读请求，就必须先执行新插入的
`C=4 ns`，再考虑原来的 E。

把 E 提前从队列拿走并最终无条件执行，会越过 C；把 `m_currentTs` 提前设成 E 的时间，
又会使 C 的时间差变成负值。因此代码把事件取出、ns-3 时间更新都放在 hook 之后。

### 3.2 `PreEventHook()` 的完整推进逻辑

下面保留源码的关键顺序，省略日志和单位转换：

```text
PreEventHook(candidate):
    if 没有 MemorySystem:
        return
    if candidate.time == currentTime:
        return
    assert candidate.time > currentTime

    m = memory.GetCurrentTime()
    assert m <= currentTime
    T = memory.GetClockPeriod()
    a = candidate.time

    while m + T <= a:
        assert m == memory.GetCurrentTime()
        m = m + T
        assert m >= currentTime
        memory.Tick()

        assert events 非空
        a = min(a, events.PeekNext().time)
```

关键不是“连续调用若干次 tick”本身，而是每轮之后的
`a = min(a, events.PeekNext().time)`。一次 tick 可以通过 callback 插入新事件，推进上限
必须立即缩短。当前待处理事件仍留在队列中，所以 hook 有一个真实的时间上限，队列也
不会仅因这次预查看就变空。

这里没有一次性计算固定 tick 次数然后不再检查事件队列。没有新事件时，次数等价于：

```text
K = floor((a - m_initial) / T)
```

若 tick 中产生新事件，实际次数可以更少。

### 3.3 边界为何是 `<=`，而不是向上取整

循环判断 `m + T <= a`，意味着：

- 下一事件恰好在周期边界：先完成该边界的 tick，再执行该时间的事件。
- 下一事件位于两个边界之间：只完成较早边界，随后直接执行 ns-3 事件。
- 下一事件与当前 ns-3 事件同时间：不再 tick，继续处理这个时间点的事件。

例如 `m=2 ns`、`T=1 ns`：

| 下一事件时间 | 执行的 tick | 事件执行时内存时间 |
| ---: | --- | ---: |
| `2.6 ns` | 无 | `2 ns` |
| `3 ns` | `3 ns` | `3 ns` |
| `3.6 ns` | `3 ns` | `3 ns` |
| `5 ns` | `3,4,5 ns`，前提是途中没有更早的新事件 | `5 ns` |

在非对齐时刻到达的内存请求，会进入当前控制器状态，随后由下一次 tick 推进；适配器
没有额外为请求创建一个“先对齐到上升沿再入队”的事件。请求入队与命令执行是两件事。

### 3.4 因果顺序的依据

正常进入 hook 时，内存不领先当前事件；第一个待执行 tick 的时间不早于 `n`。
每轮只推进到不晚于 `a` 的边界。Ramulator callback 把影响 ns-3 的操作投递在本轮
内存时间，随后 hook 重查队首：

1. 若没有新事件，就可以继续推进下一个完整周期。
2. 若本轮在 `m` 时刻插入完成或重试事件，上限缩到 `m`；下一轮的 `m+T` 必然超过它，
   hook 因而返回。
3. `RemoveNext()` 从更新后的队列取出实际最早事件，先处理这个事件对请求流的影响。

可以把这个过程理解为一种保守推进：只把内存推进到当前已知事件允许的边界，一旦
内存自己产生了需要 ns-3 处理的事件，就把执行权交回事件循环。这里没有乐观执行后的
回滚，也没有让两套模型各自跑一段后再修正时间。

## 4. callback 桥接：保持 ns-3 时间不变，按内存时间投递

### 4.1 完成和重试为什么不能直接调用上层

`MemorySystem::Send()` 给每个 Ramulator 原子事务绑定的完成 lambda 使用：

```cpp
Simulator::Schedule(GetCurrentTime() - Simulator::Now(),
                    &MemorySystem::RequestFinished, this, req);
```

此时 hook 中的 `Simulator::Now()` 仍是上一事件的 `n`。相对延迟取 `m-n`，事件绝对
时间就是 `n+(m-n)=m`。例如 `n=2 ns`、当前 tick 已到 `m=5 ns`，投递延迟为 `3 ns`。

若这里用 `ScheduleNow()`，完成会被错误地投递到 `2 ns`；若直接调用
`RequestFinished()`，buffer 和 packet 处理也会观察到旧的 ns-3 时间。
所以“直接 tick”并不意味着“直接执行包级完成回调”。

控制器容量释放的通知采用相同思想：

```text
Ramulator dequeue callback
  -> TxnQueue 减少计数
  -> 空槽达到一个 chunk 所需事务数时 TryWakeup()
  -> OffChipBuffer::SendDone()
  -> 若 scheduler.NeedWake():
       Schedule(m - n, scheduler.Schedule)
```

容量镜像在 tick 调用栈中立即更新，但真正重新投递上层请求的动作进入 ns-3 事件队列。
这区分了“内存内部状态变化”和“把执行权交给包/请求模型”。

### 4.2 事件发生时间与事务统计时间

完成事件在 callback 当时的内存时间执行。`RequestFinished()` 另将事务时间戳转换为：

```text
startTime  = (req.arrive + 1) * T
finishTime = req.depart * T
```

统计中的 `depart` 和实际 callback 所在 tick 不应被概念性地合并。当前控制器每个
channel 每 tick 最多处理一个到期 pending 请求；多个请求同周期到期时，callback 可以
在后续周期才被处理。因此事件投递取当前内存时间，统计字段保留源码中的事务时间戳。

WCache forwarding 是另一条路径：它发生在 ns-3 请求入队处理中，不推进 Ramulator，
故用 `ScheduleNow()` 在当前 ns-3 时间完成转发是有意的建模选择，不能与 tick 内的
Ramulator 完成 callback 混用。

## 5. 时间轴：新事件抢在旧目标之前，同时间仍按 uid 排序

### 5.1 tick 途中产生更早事件

假设 `T=1 ns`，`n=m=0`，事件队首原本是 `E=5 ns`，第三个 tick 产生完成 C：

```text
动作                         n      m      下一事件 / 推进上限
Peek E                       0      0      E@5
Tick 1                       0      1      E@5
Tick 2                       0      2      E@5
Tick 3，插入 C@3             0      3      C@3，a 缩为 3
检查 3+1 <= 3：不成立        0      3      hook 返回
RemoveNext，执行 C           3      3      C 可以继续产生新事件/请求
重新进入 ProcessOneEvent     3      3      再看此时真正的队首
```

不能预先 tick 完 `4、5 ns` 再处理 C，因为 C 可能释放 buffer、发出新的 read/write，
这些变化会影响后续两个周期的内存行为。

### 5.2 同时间没有“内存完成优先级”

事件排序键为 `(timestamp, uid)`，其中 uid 在事件插入时递增；context 不参与排序。
若原事件 E 已在 `3 ns`，tick 到 `3 ns` 时新插入完成 C，那么 E 的 uid 更小：

```text
先 tick 到 3 ns
执行 E@3（较早插入）
执行 C@3（较晚插入）
```

第二个同时间事件不再触发 tick。`ScheduleNow()` 同样通过插入当前时间、较大 uid 的
新事件实现，不是递归立即执行，也不会抢到已排队的同时间事件之前。

因此当前代码定义的是“先推进到该周期边界，然后按 ns-3 原有同时间顺序执行”，
不是“所有 DRAM 完成都比同时间的网络事件先执行”。仿真结果的解释应遵循这一约定。

## 6. 多实例算法：一个事件队列，所有内存逐周期锁步

星型 helper 安装 `SwitchSimulatorImpl` 并挂接唯一 router 的 MemorySystem。
`MultiNodeBase` 安装 `MultiNodeSimulatorImpl`；leaf-spine helper 将 spine、leaf 的
MemorySystem 依次加入同一个实例向量。它们共用一个 ns-3 事件队列。

`MultiNodeSimulatorImpl::PreEventHook()` 的核心是：

```text
若没有内存实例，或下一事件与当前事件同时间：返回
检查每个实例的内存时间不晚于当前 ns-3 时间
m = 检查循环最后一个实例的时间
T = 第一个实例的 ClockPeriod
while m + T <= a:
    for mem in memories:  // 按加入顺序串行
        assert mem.GetCurrentTime() == m
        mem.Tick()
        a = min(a, events.PeekNext().time)
    m = m + T
    assert m >= currentTime
```

每次外循环代表一个共同周期。即使第一个内存实例 tick 后插入 `C@(m+T)`，当前轮也
会让其他实例完成同一周期，然后才返回 ns-3；不会执行 C 后再让其他实例补这个周期。
在各实例同周期、同起点的前提下，ns-3 重新获得执行权时，所有内存实例都处在同一
时钟边界。

这不是多线程并行仿真：不同内存按向量顺序串行 tick，共享事件队列。若多个实例在同一
周期插入事件，它们还会通过插入顺序影响同时间 uid 顺序。

当前代码取第一个实例的周期，并在循环里断言各实例当前时间相等；没有实现异构周期
的边界归并。正常使用依赖所有实例同周期、同起点、同步推进。现有 leaf-spine AI
场景将 leaf/spine 的 `dramClockPeriodPs` 都设为 1000，但这只是该场景配置，不是
所有配置都会自动归一化。

## 7. 效率来自哪里：省掉周期事件，不省掉周期计算

### 7.1 与每周期安排一个 ns-3 事件的区别

若每个 DRAM 周期都通过 `Schedule(T, Tick)` 驱动，推进 `K` 个周期需要额外的
`K` 次事件创建、入队、出队和分派；多实例单独注册时数量还可能乘以内存实例数。

当前实现把这些 tick 放进 `PreEventHook()` 的 C++ 循环里，普通事件队列只接收网络
事件、原子事务完成事件、背压重试等需要与 ns-3 模型交互的操作。
它减少的是事件管理开销，仍会实际执行每一个 Ramulator 周期。

默认事件容器由 `Simulator::SetImplementation()` 按 `SchedulerType` 创建，默认值是
`MapScheduler`。它使用按 `(time, uid)` 排序的 `std::map`；插入为 `O(log E)`，
查看队首为 `O(1)`，通过首迭代器删除为摊还 `O(1)`，`E` 为排队事件数。
每次 tick 的队首检查因此较轻，但不同容器可能有不同成本。

### 7.2 成本分解

令 `M` 为内存实例数，`K` 为推进周期数，`R` 为实际投递的完成/重试事件数：

| 部分 | 当前仍需执行的工作 |
| --- | --- |
| 内存模拟 | 单实例 `K` 次 tick，多实例 `M*K` 次 tick，每次内部还遍历 channel/控制器 |
| 推进上限检查 | 单实例每 tick 一次，多实例每个实例 tick 后一次 `PeekNext()` |
| 回到 ns-3 | 每个完成/重试事件正常入队与执行，约有 `R` 次插入 |
| ns-3 同时间事件 | 逐个处理，但不重复推进 DRAM |

chunk 批量投递减少跨接口的发送调用，但原子事务仍各自绑定完成 callback；并没有把
所有原子完成自动合并成一个 bundle 级 ns-3 事件。容量释放路径也没有 `EventId` 去重，
同一时刻可能安排多个 scheduler 唤醒事件。这里不声称已实现这些额外优化。

### 7.3 为什么不能只看网络事件就跳过空闲周期

一次 `HBMSystem::tick()` 会增加内存时钟、推进 DRAM，再逐个 tick controller。
控制器内部还维护 pending 完成、refresh 和命令时序约束。上层没有待发请求，不代表
内存内部没有即将到期的动作。

若要进一步跳过周期，至少需要 Ramulator 暴露“下一次可能改变状态的时间”，并提供
与逐周期执行等价的状态推进方法；上限仍须与 ns-3 最早事件取最小值，每次产生新的
跨模型事件后仍须重新检查。当前接口只有 `Tick()`，没有这样的跳时钟 API。
所以当前算法是**保留周期精度、减少事件队列操作**，不是离散化掉 DRAM 的周期模型。

## 8. 与对齐算法相关的两层内存调度

这两层决定“某个 tick 会产生什么通知”，但不决定 ns-3 的事件排序。

### 8.1 ns-3 chunk 请求调度器

`DramRequestScheduler::Schedule()` 重复调用 `ScheduleNextReq()`，成功就继续，第一次
背压失败即停。读使用 FIFO 且优先于写；写使用 `(rank, enqueueSequence)` 最小值优先，
相同 rank 因显式入队序号保持先到先服务。队首失败时不会搜索其他可发送 channel。

正常请求入队直接同步调用该调度器；背压恢复在内存时间安排 ns-3 重试事件。
WCache 读命中则直接安排当前 ns-3 时间的 forwarding 完成。由此形成“入队尝试一次，
受阻后等待通知”的机制，而非周期性轮询内存容量。

### 8.2 Ramulator 命令调度器

当前 HBM YAML 选择 `HBMController`、`FRFCFS` 和 `HBMRefresh`。
每个 controller tick 的顺序是：增加时钟；处理至多一个到期 pending 请求；推进刷新；
选择命令；更新插件；发出命令并调整请求所在队列。pending 包括读和写，虽然完成函数
名为 `serve_completed_reads()`。每个 controller 每 tick 最多发一条命令。

选择优先级为 `active_buffer → priority_buffer → txn_queue`。
[FRFCFS 实现](../../third-party/ramulator/src/dram_controller/impl/scheduler/generic_scheduler.cpp)
在当前候选 buffer 中先为每个请求计算 prerequisite command，再线性比较：

```text
只有一个候选的下一命令 ready：选 ready 的
两者 ready 状态相同：选 arrive 更早的
```

这里没有显式按 `check_rowbuffer_hit()` 排序；行命中通过“下一条命令是 RD/WR 还是
PRE/ACT”间接影响候选。不能直接套用“全局 row-hit 优先”解释这个定制实现。
这些周期内选择最终产生容量释放或原子完成 callback，再由第 4 节的桥接回到 ns-3。

## 9. 生命周期和适用边界

- **必须挂到专用 simulator。** `MemorySystem::Tick()` 不自我注册周期事件；普通
  `DefaultSimulatorImpl` 的 hook 不推进内存。`SetupSimulator()` 和
  `AttachMemorySystem()` 是闭环的一部分，见 [第 12 章](12_experiment_framework.md)。
- **SRAM-only 是正常退化路径。** 没有内存实例时 hook 直接返回，ns-3 照常处理事件。
- **没有自动 drain。** `Run()` 只在事件队列非空且没有 stop 标志时继续；Ramulator
  pending 请求本身不会使这个条件成立。队列耗尽后，不会独立 tick 到内存全部完成。
- **Stop 是普通事件。** `Stop(delay)` 安排一个事件，hook 可先推进到该停止边界；
  `Stop()` 置位后不会继续处理剩余事件。若 stop 和新内存完成同时间，仍按 uid 顺序，
  可能先 stop 而不执行该完成。`Finalize()` 也不等于排空 pending 请求。
- **跨线程投递不是另一套 DRAM 时钟。** 非主线程的 `ScheduleWithContext()` 先写入
  加锁的旁路 list，Run 开头和每个事件后再导入主事件队列；时间和 uid 顺序最终仍由
  主 Scheduler 决定。当前 Ramulator tick 与 callback 在主线程同步调用。

阅读时可从 `ProcessOneEvent → PreEventHook → MemorySystem::Tick → HBMSystem::tick`
向下追，再沿 `callback → Schedule(m-n) → RequestFinished/SendDone` 返回。
重点核对的是：事件有没有在 hook 前被提前移除、tick 后有没有重查队首、时间差是否
非负，以及多实例是否在交还执行权前完成同一周期。

本章是源码算法说明，不包含本次性能基准或新增运行时实现。`dram-scheduler` focused
suite 可以验证请求排序与拒绝重试，但不覆盖上述真实 tick/事件对齐；验证整条闭环需
使用挂接了真实 MemorySystem 的 star 或 leaf-spine 场景。
