# 2. packet rank 的统一抽象

这一章回答三个问题：

1. `rank` 的输入来自哪里
2. `rank` 在代码里怎么被算出来
3. 为什么缓冲层只看 `finalRank`

## 1. rank 的输入不是缓冲层自己生成的

先看应用层发包代码：

```cpp
Ptr<Packet> packet = Create<Packet>(pktSize);
MyFlowIdTag flowidtag;
flowidtag.SetMyFlowId(m_flowId);
packet->AddPacketTag(flowidtag);

TenantTag tag;
tag.SetTenantId(flow_info[m_flowId].size);
packet->AddPacketTag(tag);
m_socket->Send(packet);
```

这里写入了两个 tag：

- `MyFlowIdTag`
  应用自定义的 flow 标识
- `TenantTag`
  给调度算法用的“优先级/tenant 类别”

对 `SFF`、`Worse` 这类算法来说，真正参与 rank 计算的是 `TenantTag`。

## 2. `QueueDisc` 先把包映射成 flow id

`DoEnqueue` 并不是直接拿 tag 当 flow id，而是先从 TCP/UDP 头中提端口：

```cpp
int SBM_BBQ2::GetFlowId(Ptr<QueueDiscItem> item)
{
  ...
  if (proto == 6) {
    TcpHeader th;
    ...
    sport = th.GetSourcePort ();
    dport = th.GetDestinationPort ();
  } else if (proto == 17) {
    UdpHeader uh;
    ...
    sport = uh.GetSourcePort ();
    dport = uh.GetDestinationPort ();
  }

  int fid = 65534;
  if (sport < 65500)      fid = sport;
  else if (dport < 65500) fid = dport;
  return fid;
}
```

所以本仓库里的 flow id 语义是：

- 优先取源端口
- 否则取目的端口

这和 `README_SBM.md` 里“用端口号作为 flow id”是对上的。

## 3. `exp*.txt` 决定每条 flow 走哪棵 PIFO 树

调度配置由 `ReadScheduleAlgo` 解析：

```cpp
if (in_pifo_section) {
  int pifoid; std::string schedule_algorithm;
  iss >> pifoid >> schedule_algorithm;
  ...
  children.emplace_back(cid, ispifo, param);
  scheduler.totalWeight += param;
  scheduler.m_flowParam[cid] = param;
}
else if (in_flow_section) {
  ...
  flowpath[flowid] = path;
}
```

解析结果落到两个核心状态：

- `pifo_map`
  每个 PIFO 节点用什么算法、有哪些孩子
- `treepath`
  每条 flow 经过哪些 PIFO 节点

## 4. rank 真正是在 `rank_cal` 里生成的

下面是最关键的代码摘录：

```cpp
double SBM_BBQ2::PifoTreeScheduler::rank_cal(const Pkt &pkt,
                                             int flowid,
                                             int pifoid,
                                             DataRate LinkRate)
{
  if (pifo_map[pifoid].schedule_algorithm == "VC") {
    ...
    double finish_time = start_time + (pktBits * totalWeight) /
                                      (LinkRate.GetBitRate() * weight);
    return finish_time;
  } else if (pifo_map[pifoid].schedule_algorithm == "FIFO") {
    return Simulator::Now().GetSeconds();
  } else if (pifo_map[pifoid].schedule_algorithm == "SP") {
    int priority = m_flowParam[flowid];
    double rank = double(priority)*1e6 + (PriorityLastPacket[priority]++);
    return rank;
  } else if (pifo_map[pifoid].schedule_algorithm == "SFF") {
    TenantTag tag;
    uint32_t key = 0;
    if (item->GetPacket()->PeekPacketTag(tag)) {
      key = tag.GetTenantId();
    }
    uint64_t &seq = last_seq_per_key[key];
    double rank = static_cast<double>(key)*1e6 + (seq++);
    return rank;
  } else if (pifo_map[pifoid].schedule_algorithm == "Worse") {
    TenantTag tag;
    uint32_t key = 0;
    if (item->GetPacket()->PeekPacketTag(tag)) {
      key = tag.GetTenantId();
    }
    double rank = static_cast<double>(key)*1e11 + (last_seq++);
    return rank;
  }
  return Simulator::Now().GetSeconds();
}
```

从这段代码可以直接读出：

- `VC` / `FIFO` / `SP` / `RR`
  都是调度器自己的 rank 语义
- `SFF` / `Worse`
  需要从 `TenantTag` 取类标识

也就是说，Themis 并没有再发明一套新的“缓存优先级”。缓存层直接复用调度层生成的 rank。

## 5. 多层 path 最后只把 `ranks.back()` 交给缓冲器

`doenqueue()` 里真正把 rank 交给缓冲器的代码是：

```cpp
std::vector<double> ranks;
for (int pid : path) {
  ranks.push_back(rank_cal(pkt, fid, pid,LinkRate));
}

double finalRank = ranks.back();
...
m_buffer->AcceptPacket(pkt.pktItem, fidpid, finalRank);
PIFO::PifoItem finalItem(finalRank, pktPtr, fid, pktid, path.back());
pifo_map[path.back()].pifo_queue.push(finalItem);
```

所以当前实现的约束非常明确：

- 中间层 path 上也会算 rank
- 但真正进缓冲器和 root PIFO 的，是 path 最末端的 `finalRank`

这就是为什么后面的 admission/swap-out/swap-in 都只看一个 rank 值，而不是一整条 path 的多维状态。
