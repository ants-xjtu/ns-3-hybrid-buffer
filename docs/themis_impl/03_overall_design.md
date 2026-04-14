# 3. Themis 的整体思路

如果只从代码角度看，`BBQ2` 的整体设计可以压缩成一句话：

> root PIFO 决定“谁逻辑上最该先发”，`SBM_buffer_BBQ2` 决定“这个包现在应该驻留在 SRAM 还是 HBM”，并通过迁移让两者尽量一致。

## 1. 调度器和缓冲器的连接点只有两个

### 入队时

```cpp
m_buffer->AcceptPacket(pkt.pktItem, fidpid,finalRank);
PIFO::PifoItem finalItem(finalRank, pktPtr, fid, pktid, path.back());
pifo_map[path.back()].pifo_queue.push(finalItem);
```

这两句分别做了两件不同的事：

- `AcceptPacket`
  决定物理驻留位置
- `pifo_queue.push`
  决定逻辑调度顺序

### 出队时

```cpp
if (m_buffer->IsPacketInHBM(fidpid)) {
  ...
  return Pkt(nullptr, -1);
} else {
  m_buffer->PopFromWorking(fidpid);
  dequeuefromSRAM++;
}
```

出队时调度器不会重新决定 rank，只会问缓冲器一句：

- 这个最小 rank 包现在在 SRAM 还是 HBM？

## 2. `PacketQueue` 和 root PIFO 的职责完全不同

这两个结构名字都像“队列”，但含义不同。

### root PIFO

```cpp
std::priority_queue<PifoItem,std::vector<PifoItem>,CompareItem> pifo_queue;
```

它只关心：

- rank 最小的是谁

### `PacketQueue`

```cpp
using Data = std::tuple<FidPid, uint32_t, double>;
std::multiset<Data, PktComp> PacketQueue;

struct PktComp {
  bool operator()(const Data& x, const Data& y) const {
    return std::get<2>(x) < std::get<2>(y);
  }
};
```

它是缓存层的全局有序索引，主要用来：

- 从尾部找 rank 最大的 SRAM 包做 swap-out
- 从尾部找 rank 最大的 SRAM 包做 drop

所以：

- PIFO 面向“谁先发”
- `PacketQueue` 面向“谁该被迁走/驱逐”

## 3. Themis 的整体闭环其实只靠四个状态

最关键的不是函数名，而是这四个状态如何彼此约束：

```cpp
std::multiset<Data, PktComp> PacketQueue;
std::multiset<Data, HbmComp> HbmIndex;
std::unordered_map<RowKey, std::unordered_set<FidPid>, RowKeyHash> row2packets;
std::unordered_map<FidPid, PacketState> m_packetState;
```

可以把它们理解成：

- `PacketQueue`
  SRAM 侧“最差包”的选择器
- `HbmIndex`
  HBM 侧“最好包”的选择器
- `row2packets`
  把“最好包”扩展成一批 row-local 的包
- `m_packetState`
  记录每个包当前处于哪个阶段

只要这四个状态同步更新，Themis 就能形成 admission / swap-out / swap-in 的闭环。

## 4. `PacketState` 是所有状态转移的锚点

```cpp
struct PacketState {
  uint32_t location;
  bool ispacketMoving;
};
std::unordered_map<FidPid, PacketState> m_packetState;
```

这里的两个字段分别表示：

- `location == 0`
  在 SRAM
- `location == 1`
  在 HBM
- `ispacketMoving == true`
  正在被批量写入、读出或出队读服务，不能再次参与选择

这个结构在后面几乎每个关键函数里都会出现：

- admission 时写入
- swap-out 前置标记
- swap-in 前置标记
- HBM 出队读时标记

所以理解 `m_packetState`，就理解了整个实现的状态机。
