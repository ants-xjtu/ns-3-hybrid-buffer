# 6. Off-chip Min Rank：HBM 最小 rank 记录

论文把 “当前 DRAM 中最小的 rank” 当成 admission 的全局基准。本章只解释这件事在代码里到底存在哪里，怎么更新，谁会用它。

## 1. `Off-chip Min Rank` 不是单独变量，而是 `HbmIndex.begin()`

先看头文件定义：

```cpp
using Data = std::tuple<FidPid, uint32_t, double>;

struct HbmComp {
  bool operator()(const Data& a, const Data& b) const {
    const double ra = std::get<2>(a), rb = std::get<2>(b);
    if (ra != rb) return ra < rb;
    return std::get<0>(a) < std::get<0>(b);
  }
};

std::multiset<Data, HbmComp> HbmIndex;
std::unordered_map<FidPid, std::multiset<Data, HbmComp>::iterator> hbmIter;
double m_admissionRankThreshold = std::numeric_limits<double>::infinity();
```

这里已经把 off-chip min rank 的实现方式说死了：

- `HbmIndex` 按 rank 升序排序
- rank 相同再按 `fidpid` 排序
- `m_admissionRankThreshold` 只是从 `HbmIndex` 里投影出来的一个缓存值

所以在这份实现中：

- **HBM 中最小 rank 的真实来源是 `HbmIndex.begin()`**
- **`m_admissionRankThreshold` 只是为 admission 方便读取**

## 2. threshold 的更新函数很短，但意义非常关键

```cpp
void SBM_buffer_BBQ2::UpdateAdmissionThreshold() {
  m_admissionRankThreshold = HbmIndex.empty() ? std::numeric_limits<double>::infinity()
                                              : std::get<2>(*HbmIndex.begin());
}
```

这段代码对应论文里的两条规则：

- HBM 为空时，record = INF
- HBM 非空时，record = 当前最小 off-chip rank

也就是说，论文中的全局状态在实现里并没有额外魔法，就是一个 `multiset` 最小元素。

## 3. 谁负责把包插进 `HbmIndex`

主要有两条路径：

### 3.1 admission 直写完成

```cpp
pkt2blocks[fidpid] = locs;
m_packetState[fidpid] = PacketState{1, false};

IndexRowsForPacket(fidpid, locs);
auto it = HbmIndex.insert(data);
hbmIter[fidpid] = it;

UpdateAdmissionThreshold();
UpdateSramStats();
```

### 3.2 swap-out 批写完成

```cpp
m_packetState[fidpid].location = 1;
auto it2 = HbmIndex.insert(Data{fidpid, pktSize, rank});
hbmIter[fidpid] = it2;
UpdateAdmissionThreshold();
UpdateSramStats();
```

这两条路径都说明一个事实：

- 包只有在“真正完成写入 HBM”之后，才会参与 off-chip min rank 计算

## 4. 谁负责把包从 `HbmIndex` 删除

### 4.1 HBM 队首包开始被服务时

`dodequeue()` 在真正发起 HBM 读之前，就会先把这个包从 `HbmIndex` 中摘掉：

```cpp
auto hit = m_buffer->hbmIter.find(fidpid);
if (hit != m_buffer->hbmIter.end()) {
  m_buffer->HbmIndex.erase(hit->second);
  m_buffer->hbmIter.erase(hit);
  m_buffer->UpdateAdmissionThreshold();
}
```

注意这个时机很重要：

- 不是读完才删
- 而是“开始服务这个 HBM 包”就删

这样后续 admission 比较到的阈值就是“剩余 HBM 内容”的最小 rank，而不是把已经在读的包也算进去。

### 4.2 `FreeHBMBlocks()` 的兜底删除

```cpp
auto hit = hbmIter.find(fidpid);
if (hit != hbmIter.end()) {
  HbmIndex.erase(hit->second);
  hbmIter.erase(hit);
}
UpdateAdmissionThreshold();
UpdateSramStats();
```

所以无论是出队读还是回拉释放，最终都会保证：

- `HbmIndex`
- `hbmIter`
- `m_admissionRankThreshold`

三者同步更新。

## 5. `UpdateSramStats()` 还会统计 SRAM 里有多少“比 HBM 阈值更差”的包

```cpp
for (auto it = PacketQueue.rbegin(); it != PacketQueue.rend(); ++it) {
  double rk = std::get<2>(*it);
  if (rk > m_admissionRankThreshold) {
    FidPid fp = std::get<0>(*it);
    auto sit = m_packetState.find(fp);
    if (sit != m_packetState.end() && sit->second.location == 0) {
      m_sramHigherThanHbmCount++;
    }
  } else {
    break;
  }
}
```

这段代码统计的是：

- SRAM 中 rank 比当前 off-chip min rank 还大
- 也就是“理论上更应该去 HBM”的包

它本来是为了 `TryBufferMove()` 的后台纠偏逻辑准备的。

## 6. 为什么这套结构比单个变量更有用

如果只有一个最小 rank 变量，代码还需要额外回答：

- 哪个包对应这个最小值？
- 当它被删掉后，下一个最小值是多少？
- 某个具体 `fidpid` 被迁移或出队时怎么 O(log n) 删除？

`HbmIndex + hbmIter` 直接把这些问题一起解决了：

- `HbmIndex.begin()` 给出最小 rank
- `hbmIter[fidpid]` 让删除不需要遍历

所以这里的实现并不只是“功能正确”，而是数据结构选型也很贴近运行需求。
