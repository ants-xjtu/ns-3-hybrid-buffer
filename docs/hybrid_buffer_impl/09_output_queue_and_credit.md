# 09. 端口输出队列与 Credit

本章解释当前主线里端口侧到底由谁负责、credit 是怎么发的、VOQ 与端口 queue disc 是如何拼在一起的。

## 1. 主要源码文件

- `src/traffic-control/model/output-queue-manager.h`
- `src/traffic-control/model/output-queue-manager.cc`
- `src/traffic-control/model/output-queue-disc.h`
- `src/traffic-control/model/output-queue-disc.cc`
- `src/traffic-control/model/credit-scheduler.h`
- `src/traffic-control/model/credit-scheduler.cc`
- `src/traffic-control/model/traffic-manager.cc`

## 2. `OutputQueueManager` 的角色

`OutputQueueManager` 不是 VOQ，也不是底层 NetDevice queue。它夹在：

- `TrafficManager`
- 端口 root `QueueDisc`

之间，负责两个东西：

- egress buffer 占用。
- credit 发放。

它内部持有：

- `m_queueDisc`
- `m_portId`
- `m_creditSize`
- `m_egressBufferSize`
- `m_stats.egressBufferOccupy`

`OutputQueueManager` 只维护端口侧的 root `QueueDisc` 和 egress 记账；它不判断 packet 是否
已经从 SRAM/DRAM 读回。这个判断由 `OutputQueueDisc::DoDequeue()` 根据
`Packet::GetTmReadComplete()` 完成。

## 3. 初始化与 trace 连接

### 3.1 `SetRootQueueDisc(queueDisc)`

这个函数除了保存 `m_queueDisc` 外，还做了一个关键动作：

- 连接 root queue disc 的 `Dequeue` trace 到 `OutputQueueManager::PacketDequeued()`

因此，端口 queue disc 每送走一个 item，`OutputQueueManager` 都能更新自己的 egress buffer 记账并决定要不要继续发 credit。

接线代码就是：

```cpp
m_queueDisc = queueDisc;
m_queueDisc->TraceConnectWithoutContext(
    "Dequeue",
    MakeCallback(&OutputQueueManager::PacketDequeued, this));
```

## 4. 端口收包：`Enqueue(item)`

`Enqueue()` 做的事情很直接：

1. `m_queueDisc->Enqueue(item)`。
2. 断言 enqueue 成功。
3. 调用 `m_queueDisc->Run()`。

这个函数本身不读 SRAM/DRAM。它只是把已经被 `TrafficManager` 选中的 item 放到端口根
queue disc 里，等待真实数据回读完成后继续发。`OutputQueueDisc::DoEnqueue()` 会先检查
root queue 的最大字节数；失败时会 drop，`OutputQueueManager::Enqueue()` 当前通过断言把
该失败视为错误。

核心逻辑只有：

```cpp
bool success = m_queueDisc->Enqueue(item);
NS_ASSERT_MSG(success, "OutputQueueManager::Enqueue: oq enqueue failed");
m_queueDisc->Run();
```

`OutputQueueDisc::DoDequeue()` 对队首还有一层门控：`TmReadComplete == false` 时返回
`nullptr`，所以 `QueueDisc::Run()` 不会把尚未完成底层读取的 item 发送到 NetDevice。底层
读取完成后，`TrafficManager::ReadComplete()` 再调用 `OutputQueueManager::Run()`。

## 5. credit 发放

credit 机制本身最好配合一张闭环图来看：

![图 9-1：端口 credit 闭环](figures/09-credit-loop.png)

读图时可以把它理解成一个 pull loop：端口 dequeue 释放 egress buffer，`OutputQueueManager`
在随后事件中发新 credit，`TrafficManager` 再用该 credit 去 scheduler 中拉取下一批 VOQ
item，而不是由 VOQ 主动往端口推数据。

### 5.1 `CreditGrant()`

这是端口 credit 机制的关键函数。

源码逻辑是：

1. `creditRemain = m_creditSize`
2. 如果：
   - `m_sendCredit` 已注册
   - `GetEgressBufferRemain() >= m_creditSize`
3. 则：
   - 先把 `egressBufferOccupy += m_creditSize`
   - 调用 `m_sendCredit(m_portId, creditRemain)`
   - 再根据剩余未消耗 credit 扣回 `egressBufferOccupy -= creditRemain`

这个写法说明：

- 发 credit 之前，端口先假定自己预留了一个 `CreditSize` 的 egress buffer。
- 真正消费了多少，由 `TrafficManager::CreditReceived()` 里的 scheduler 决定。
- 如果没用完，对应容量会立即退回。

`creditRemain` 通过引用传入 `TrafficManager::CreditReceived()`。Themis 端口已经被
readback block 时，`CreditReceived()` 直接返回；Themis VOQ 也可能返回 `true + empty
items` 作为读回阻塞 sentinel。这两种情况都不会消费 credit，随后未使用的容量会被
`CreditGrant()` 退回。

关键代码是：

```cpp
uint32_t creditRemain = m_creditSize;
if (!m_sendCredit.IsNull() && GetEgressBufferRemain() >= m_creditSize) {
    m_stats.egressBufferOccupy += m_creditSize;
    m_sendCredit(m_portId, creditRemain);
    m_stats.egressBufferOccupy -= creditRemain;
}
```

`creditRemain` 用引用回传，所以 scheduler 可以把未消耗掉的 credit 退回来；真正选出的
item 占用的 credit 会留在 `egressBufferOccupy` 中，直到 queue disc 的 `Dequeue` trace
再按 item size 释放。

### 5.2 `CreditRequest()`

`CreditRequest()` 只是直接调用 `CreditGrant()`。在当前实现里，它更像是一个语义包装，用来表达“端口想再拉一批包”。

## 6. 端口出包：`PacketDequeued(item)`

因为 `SetRootQueueDisc()` 接了 `Dequeue` trace，端口 queue disc 一旦真正把 item dequeue 掉，就会触发：

- `PacketDequeued(Ptr<const QueueDiscItem> item)`

这个函数会：

1. `m_stats.egressBufferOccupy -= item->GetSize()`
2. `Simulator::ScheduleNow(&OutputQueueManager::CreditGrant, this)`

因此，端口每送走一个 item，都会通过 `ScheduleNow()` 在当前事件之后尝试再发一轮 credit。

闭环在源码里就是：

```cpp
m_stats.egressBufferOccupy -= item->GetSize();
Simulator::ScheduleNow(&OutputQueueManager::CreditGrant, this);
```

这就是 pull-based dequeue 的闭环：

- dequeue 一个 item
- 释放一部分 egress buffer
- 在下一事件中发新 credit
- 再从 VOQ 拉下一批

## 7. `TrafficManager` 如何消费 credit

端口这侧真正发出的 callback，会连到：

- `TrafficManager::CreditReceived(uint32_t port, uint32_t& credit)`

然后 `TrafficManager`：

1. 找到该端口的 credit scheduler。
2. 调用 `Schedule(credit, items)`。
3. 选出一批 item 交给 `PacketDequeued(items)`。

TrafficManagerHelper 当前为每个端口建立一个 `LeafNode`，以 `SP` 顺序遍历该端口的各
traffic class VOQ。`LeafNode` 调用 VOQ 的 public `Dequeue()`；VOQ 的 concrete class 再按
SRAM、DRAM bundle 或 Themis head-readback 语义返回结果。

所以 credit 机制的职责分工是：

- `OutputQueueManager`
  - 决定端口还有多少空间可用。
- credit scheduler
  - 决定在当前端口下从哪些 VOQ 拉包。
- `TrafficManager`
  - 把选出的包送入端口 queue disc，并发起 SRAM/DRAM 读。

对应的消费代码是：

```cpp
Ptr<ScheduleNode> scheduler = GetCreditScheduler(port);
bool ok = scheduler->Schedule(credit, items);
if (ok && !items.empty()) {
    PacketDequeued(items);
}
```

## 8. 为什么它不是 push

当前主线里，VOQ 不会因为“自己有包”就主动往端口推。必须满足：

1. 端口 queue disc dequeue 掉旧包。
2. egress buffer 释放。
3. `OutputQueueManager` 发出新的 credit。
4. credit scheduler 再去拉 VOQ。

如果 queue disc 队首已经进入 egress queue 但 `TmReadComplete` 仍为 false，本次 `Run()` 会
停在该队首；底层 callback 把 packet 标为可发送后，`TrafficManager::ReadComplete()` 会
再次调用 `Run()`。其他事件仍可能独立触发新的 credit 请求。

这也是为什么端口侧代码和 VOQ 代码要被分开：

- VOQ 只表示“包在哪里、顺序如何”。
- 端口侧决定“现在有没有空间拿更多包”。

## 9. 小结

这套设计的关键点只有一句话：

- VOQ 负责候选集合，端口 egress buffer 负责流控，credit 把两者连接起来。

因此，分析“为什么某个 VOQ 有包却没发”时，不能只看 VOQ，还要看：

- 该端口是否有 credit。
- queue disc 是否已 dequeue。
- 端口是否被 Themis readback block。
