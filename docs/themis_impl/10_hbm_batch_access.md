# 10. HBM batch access：block 分配与时序模型

这一章只看两个底层问题：

1. 一批包写入 HBM 时，block 怎么分配
2. 一次批读/批写的延迟是怎么计算出来的

## 1. `AllocateHBMBlocks()` 的输入是包长，输出是 `BlockLocation` 列表

关键代码摘录：

```cpp
const uint32_t blockSize = 32;
uint32_t neededBlocks = (pktSize + blockSize - 1) / blockSize;
neededBlocks = ((neededBlocks + 15) / 16) * 16;

std::vector<uint32_t> blocksPerPC(pc_size, neededBlocks / pc_size);
for (uint32_t i = 0; i < neededBlocks % pc_size; ++i) {
  blocksPerPC[i]++;
}
```

逐句解释：

- 先把包长切成 32B block
- 再把 block 数补齐到 16 的倍数
- 然后把这些 block 平摊到 16 个 pseudo-channel

补齐到 16 的倍数这一步非常重要，因为它把“一个包的 block 数”强行对齐到 HBM 的条带化粒度。

## 2. 每个 PC 内尽量把自己的 block 放在同一 row

核心分配器是 `try_allocate_row`：

```cpp
auto try_allocate_row =
    [&](uint32_t pc, uint32_t bg, uint32_t bank, uint32_t row,
        uint32_t toAlloc,
        std::vector<BlockLocation>& outAllocated) -> bool {
      if (toAlloc == 0 || toAlloc > col_size) return false;

      std::vector<BlockLocation> temp;
      for (uint32_t col = 0; col < col_size && temp.size() < toAlloc; ++col) {
        if (!m_hbm[pc][bg][bank][row][col]) {
          temp.emplace_back(pc, bg, bank, row, col);
        }
      }
      if (temp.size() != toAlloc) return false;

      for (const auto& blk : temp) {
        m_hbm[blk.pc][blk.bg][blk.bank][blk.row][blk.col] = true;
        outAllocated.push_back(blk);
      }
      ...
      return true;
    };
```

这里的策略不是“在整个 HBM 地址空间上找连续空闲段”，而是：

- 对每个 PC 单独决定它那部分 block
- 尽量让这些 block 落在同一个 `(pc, bg, bank, row)` 上
- 只有这一 row 放不下时才去找别的 row / bank / bg

所以这份实现的 locality 重点是：

- **PC 间均匀条带化**
- **PC 内 row 局部性**

## 3. 时序模型的状态不是一个总 busy time，而是 BankState + PCState

头文件里定义了两个重要状态：

```cpp
struct BankState {
  int    currentRow      = -1;
  bool   isRowOpen       = false;
  double activeUntil     = 0.0;
  double nextCommandTime = 0.0;
  double dataBusFreeTime = 0.0;
  double lastFinish      = 0.0;
  bool   lastOpWasWrite  = false;
};

struct PCState {
  double lastActivateTime = -100.0;
  std::unordered_set<int> work;
  std::unordered_set<int> standby;
};
```

可以把它们理解成：

- `BankState`
  记录单个 bank 当前开着哪一行、最早何时还能再发命令、数据总线何时空闲
- `PCState`
  记录这个 pseudo-channel 当前哪些 bank 在 work set、哪些在 standby set

所以 `CalculateDelay()` 不是把每个 block 当成独立请求，而是显式维护 bank 和 PC 的流水状态。

## 4. 读写延迟的核心逻辑在 `executeOnBank`

```cpp
double cmdIssueTime = std::max(arrivalTime, bs.nextCommandTime);
bool rowOpen = (bs.currentRow == static_cast<int>(L.row)) &&
               (cmdIssueTime <= bs.activeUntil);

if (!rowOpen) {
  double prechargeStart = std::max(cmdIssueTime, bs.nextCommandTime);
  double activateStart = prechargeStart;
  if (bs.currentRow != -1) {
    activateStart += tRP;
  }
  cmdIssueTime = activateStart + (writeOp ? tRCDWR : tRCDRD);
  bs.currentRow = L.row;
}

bs.nextCommandTime = cmdIssueTime + tCCDL;
bs.activeUntil = std::max(bs.activeUntil, cmdIssueTime + tRC);

double latency = writeOp ? WL : RL;
double dataStartTime = cmdIssueTime + latency;

double switchPenalty = 0.0;
if (bs.lastOpWasWrite && !writeOp)       switchPenalty = tWTR;
else if (!bs.lastOpWasWrite && writeOp)  switchPenalty = tRTW;
dataStartTime = std::max(dataStartTime, bs.dataBusFreeTime + switchPenalty);
double finish = dataStartTime + tBURST;
```

这段代码把 HBM 访问拆成几类代价：

- 如果 row hit：不用再 activate / precharge
- 如果 row miss：
  - 可能先 `tRP`
  - 再 `tRCDWR` 或 `tRCDRD`
- CAS 间隔受 `tCCDL` 控制
- 整行占用周期由 `tRC` 控制
- 数据返回再叠加 `WL / RL`
- 读写切换再叠加 `tWTR / tRTW`
- 最后加 `tBURST`

所以这份模型不是“一个固定 HBM 延迟”，而是会随着：

- row locality
- 读写混排
- bank 当前状态

实时变化。

### 4.1 为什么 `tBURST` 是固定 `2ns`

先看 `CalculateDelay()` 的用法：

```cpp
double finish = dataStartTime + tBURST;
```

这里 `tBURST` 代表的不是：

- activate 时间
- CAS 发射间隔
- row hit / miss 差异

而是**数据真正开始在总线上传输以后，这一次 burst 自身要持续多久**。

在这份代码里，一个最小传输单位已经被固定成了：

- `1` 个 block
- `1 block = 32B`

所以 `tBURST` 被建模成“每个 32B block 的固定数据传输时间”。它之所以写成常数，是因为在当前模型里：

- 传多少字节，不是靠改变 `tBURST`
- 而是靠 block 个数 `locs.size()` 来体现
- 每多一个 block，就多跑一次 `executeOnBank()`，多加一次 burst

换句话说，代码的抽象是：

- `row miss / row hit` 决定什么时候能开始传
- `tBURST` 决定一旦开始传，这个 block 要占多久

所以从模型结构上讲，`tBURST` 本来就应该是一个固定常数。

### 4.2 为什么偏偏是 `2ns`

这一点就不能从代码里严格推出来了。和 `tCCDL = 4 * clock_ns`、`WL = 12 * clock_ns` 不同，`tBURST` 在代码里是直接硬编码的：

```cpp
const double tBURST = 2.0;
```

也就是说：

- 它不是由 `frequence` 或 `clock_ns` 自动换算出来的
- 代码里也没有注释说明“2ns”来自哪一条具体器件规格
- README 只是沿用了同一个数值

因此更合理的理解是：

- `2ns` 是作者手工选定的一个 burst 持续时间近似值
- 用来给每个 `32B block` 附加一个固定的数据搬运代价
- 它更像工程化简化参数，而不是由当前 `1.6GHz` 时钟严格推导出来的必然结果

### 4.3 它和 `frequence = 1.6GHz` 其实并不完全自洽

当前代码里：

- `clock_ns = 1 / 1.6 = 0.625ns`

如果你强行按“若干个时钟周期的 burst”去想，那么：

- `2ns` 约等于 `3.2` 个 cycle

这不是一个很自然的整周期数。也就是说，`tBURST = 2ns` 并不像 `tCCDL = 4 * clock_ns` 那样有明确的 cycle-based 来源。

你如果从真实器件的角度看，这里确实会觉得别扭。真实 DRAM/HBM 的数据传输相位通常应当与时钟节拍对齐：

- 要么按整周期计
- 要么按 DDR 的半周期边沿计

因此 burst 持续时间一般应该能写成：

- `k * clock_ns`
- 或 `k * clock_ns / 2`

这也是为什么 `2ns = 3.2 * 0.625ns` 在物理上不太像一个“严格按时钟边沿发数”的参数。

所以这份实现更接近：

- 大部分 command timing 用 HBM2 风格参数
- burst data phase 再手工塞一个 `2ns` 常数

### 4.4 这对结果意味着什么

由于 `tBURST` 在当前模型里是固定常数：

- 连续大批量访问时，瓶颈通常还是 `tCCDL`
- `tBURST` 更多是在每个 block 上提供一个基础 data phase 代价
- 它会影响绝对带宽数值，但通常不会改变“row-local 批访问更快”的定性结论

如果后续你想把这份模型改得更自洽，可以考虑两种方向：

- 直接把 `tBURST` 改成 `k * clock_ns`
- 或者按 `blockSize / 有效数据总线带宽` 重新推导

但当前仓库代码并没有这么做，所以文档里最准确的说法仍然是：

- `tBURST = 2ns` 是一个固定的、人工设定的 burst 传输时间常数

## 5. 参数值直接写在头文件里

```cpp
double n = 1;
const double frequence = 1.6/n;
const double clock_ns = 1.0 / frequence;

const double tRCDWR = 10/n;
const double tRCDRD = 16.3/n;
const double tRC = 47/n;
const double tRP = 16.3/n;
const double tCCDL = 4 * clock_ns;
const double WL = 12 * clock_ns;
const double RL = 14.0;
const double tBURST = 2.0;
const double tWTR = 7.5/n;
const double tRTW = 30 * clock_ns;
```

因此文档里提到的 HBM 时序，不是 README 概括出来的外部设定，而是算法实现实际调用的常量。

### 5.0 `frequence` 和 `clock_ns` 到底是什么意思

这里的 `frequence` 实际上就是频率，只是变量名拼成了 `frequence`。代码写的是：

```cpp
double n = 1;
const double frequence = 1.6/n;
const double clock_ns = 1.0 / frequence;
```

在当前默认设置 `n = 1` 时：

- `frequence = 1.6`
- 单位应理解为 `GHz`
- 所以时钟周期
  `clock_ns = 1 / 1.6 = 0.625ns`

也就是说：

- `frequence`
  表示这份 HBM 时序模型采用的时钟频率
- `clock_ns`
  表示一个时钟周期对应多少纳秒

后面有些参数是按“若干个 clock cycle”来写的，所以要乘 `clock_ns` 才能变成时间：

```cpp
const double tCCDL = 4 * clock_ns;
const double WL = 12 * clock_ns;
const double tRTW = 30 * clock_ns;
```

例如：

- `tCCDL = 4 * 0.625 = 2.5ns`
- `WL = 12 * 0.625 = 7.5ns`
- `tRTW = 30 * 0.625 = 18.75ns`

而另外一些参数在代码里本来就直接按纳秒写了，所以没有再乘 `clock_ns`：

```cpp
const double tRCDWR = 10/n;
const double tRCDRD = 16.3/n;
const double tRC = 47/n;
const double tRP = 16.3/n;
const double RL = 14.0;
const double tBURST = 2.0;
```

所以这份代码的写法其实混合了两种表示法：

- 一部分参数用“周期数 × `clock_ns`”
- 一部分参数直接写“ns”

### 5.0.1 `n` 的作用是什么

`n` 是这份代码里统一缩放时序参数的系数。当前它固定为：

```cpp
double n = 1;
```

所以默认运行时没有任何缩放，所有参数都按原值使用。

如果把 `n` 改成别的值，代码会整体按同一个比例缩放时钟和部分 timing 参数。例如：

- `n = 2`
  则 `frequence = 0.8GHz`
- `clock_ns = 1.25ns`
- `tRCDWR = 5ns`
- `tCCDL = 4 * 1.25 = 5ns`

不过当前仓库并没有在别处动态修改 `n`，所以实际仿真应当直接按：

- `1.6GHz`
- `0.625ns/cycle`

来理解这份 HBM 模型。

### 5.1 按这份代码模型反推，HBM 的理论上限大约是多少

先把几个关键数代进去：

- `clock_ns = 1 / 1.6 = 0.625ns`
- `tCCDL = 4 * clock_ns = 2.5ns`
- `WL = 12 * clock_ns = 7.5ns`
- `RL = 14ns`
- `tBURST = 2ns`
- 一个 block = `32B`

`CalculateDelay()` 的 steady-state 限速点主要在这两句：

```cpp
bs.nextCommandTime = cmdIssueTime + tCCDL;
...
double finish = dataStartTime + tBURST;
```

在连续 row-hit、且不发生读写切换时：

- 一个 bank 最快每 `tCCDL = 2.5ns` 接一个 `32B` block
- `tBURST = 2ns` 反而不是瓶颈

所以单 bank 的代码级流带宽上限约为：

- `32B / 2.5ns = 12.8 GB/s`

如果只按“每个 PC 同时流一个 bank”来算，总上限就是：

- `16 PC * 12.8 GB/s = 204.8 GB/s`

但这份代码实际上还允许每个 PC 同时保留最多 `2` 个 active work banks：

```cpp
if (ps.work.size() < 2) {
  addToSetCapped(ps.work, bk, 2);
  ...
}
```

因此按这份模型最乐观的绝对上界还可以再乘以 `2`：

- `16 PC * 2 bank/PC * 12.8 GB/s = 409.6 GB/s`

也就是说，只按当前代码模型推导，HBM 的最大带宽大致落在：

- `204.8 GB/s`
  对应每个 PC 只持续服务一个 streaming bank
- `409.6 GB/s`
  对应每个 PC 两个 work bank 都被持续喂满

### 5.2 更接近当前 batch 访问模式的可达值

上面的 `204.8 / 409.6 GB/s` 是 steady-state 理论上限。对当前 `BBQ2` 更常见的 batch 访问，比较合理的估算是：

- 一个 `16KB` 级 batch
- 总共约 `480` 个 block
- 平摊到 `16` 个 PC 后每个 PC 约 `30` 个 block
- `30 <= 32`，因此每个 PC 有机会在同一 row 内完成连续访问

如果把每个 PC 看成“第一个 block row miss，后面 29 个 block row hit”，则：

写带宽近似为：

- 单 PC 时间
  `tRCDWR + WL + tBURST + 29 * tCCDL`
- 也就是
  `10 + 7.5 + 2 + 29 * 2.5 = 92ns`
- 单 PC 传输字节
  `30 * 32B = 960B`
- 单 PC 带宽
  `960B / 92ns ≈ 10.43 GB/s`
- `16` 个 PC 聚合后
  `≈ 166.96 GB/s`

读带宽近似为：

- 单 PC 时间
  `tRCDRD + RL + tBURST + 29 * tCCDL`
- 也就是
  `16.3 + 14 + 2 + 29 * 2.5 = 104.8ns`
- 单 PC 带宽
  `960B / 104.8ns ≈ 9.16 GB/s`
- `16` 个 PC 聚合后
  `≈ 146.56 GB/s`

所以如果按当前实现里“条带化到 16 个 PC、每个 PC 一次搬一整 row 内的一串 block”的访问风格估算，那么更像样的可达带宽大致是：

- 顺序批写约 `160-170 GB/s`
- 顺序批读约 `145-150 GB/s`

### 5.3 为什么这些数字会比真实 HBM 器件更乐观

这份代码的时序模型有一个重要实现特点：

- `dataBusFreeTime` 是按 `BankState` 记录的
- 不是按 `PC` 记录的
- 更不是全局共享总线记录的

也就是说，代码里更接近“每个 bank 都有自己的数据返回节拍”，而不是真实器件里更强的通道级共享约束。因此：

- 用这份代码反推出来的 `200-400 GB/s` 上限
- 应理解为“模拟器内部这套时序模型的可达上界”
- 不应该直接当成真实 HBM2 芯片的物理峰值

对论文/实验解读来说，这里的带宽推导更适合拿来说明：

- 为什么 `row-local` 批读写明显更快
- 为什么 `BBQ2` 要做 batch write 和 row-level pull
- 为什么随机小粒度访问会把带宽很快打下来

## 5.4 ns-3 的时间分辨率是 `ns`，但 HBM 时延为什么还能用浮点数

这是当前实现里一个非常重要、但很容易被忽略的细节。

脚本里确实把 ns-3 的全局时间粒度设成了纳秒：

```cpp
Time::SetResolution(Time::NS);
```

而 ns-3 的 `Seconds(double)` 最终会把浮点秒数转成 `Time`：

```cpp
inline Time Seconds (double value)
{
  return Time::FromDouble (value, Time::S);
}
```

`FromDouble` 再走到：

```cpp
inline static Time FromDouble (double value, enum Unit unit)
{
  return From (int64x64_t (value), unit);
}

inline static Time From (const int64x64_t & value, enum Unit unit)
{
  ...
  return Time (retval);
}
```

而 `Time (const int64x64_t & v)` 的构造是：

```cpp
explicit inline Time (const int64x64_t & v)
  : m_data (v.GetHigh ())
{
  ...
}
```

所以最终落到调度器里的事件时间，仍然是**当前全局分辨率下的整数 tick**。当分辨率已经被设成 `NS` 时，这个整数 tick 就是：

- 整数纳秒

### 5.4.1 这意味着什么

`BBQ2` 里的 HBM 时序计算，内部大量使用的是 `double`：

```cpp
double nowNs = triggerTimeSec * 1e9;
...
bs.nextCommandTime = cmdIssueTime + tCCDL;
bs.activeUntil = std::max(bs.activeUntil, cmdIssueTime + tRC);
...
double finish = dataStartTime + tBURST;
```

所以在 `CalculateDelay()` 内部：

- `2.5ns`
- `7.5ns`
- `18.75ns`

这些非整数纳秒小数都会正常参与运算。

但是，当它返回的 `latency` 被拿去调 `Simulator::Schedule(Seconds(latency), ...)` 时，最终事件触发时刻会被量化到：

- 整数纳秒

### 5.4.2 在当前实现里，更像“内部状态保留小数，外部事件按 ns 对齐”

这份实现不是“所有小数都直接丢掉”，因为 `BankState` / `PCState` 里的时间字段本身就是 `double`：

- `activeUntil`
- `nextCommandTime`
- `dataBusFreeTime`
- `lastFinish`

这些状态会把 `2.5ns`、`18.75ns` 一类小数继续保留下来，并影响后续 `CalculateDelay()` 的比较和排队。

但与此同时，真正交给 ns-3 事件系统的回调，比如：

- `CompleteFlushHbmWriteBuffer`
- `CompleteMoveBatchToHBM`
- `CompletePullRow`
- `FreeHBMBlocks`
- `UnlockDequeue`

它们的触发时刻会落在纳秒网格上。

所以更准确的理解应当是：

- **HBM 内部时序状态**
  可以保留亚纳秒小数
- **ns-3 事件触发时间**
  只能落在整数纳秒

### 5.4.3 这会带来什么误差

对正数延迟而言，当前这条转换路径更接近：

- 把 `double` 秒数转成定点数
- 最后取整数部分作为 `Time` tick

因此一个事件的触发时间相对理想连续时间，量化误差大致在：

- 小于 `1ns`

例如：

- `18.75ns`
  不会在模拟器事件层面精确落到 `18.75ns`
- 最终只会落到某个整数纳秒时刻

所以这份模型的语义不是“完全连续时间 HBM”，而是：

- **内部 bank 时序用浮点近似连续时间**
- **外部回调和包可见行为用 ns 粒度离散时间**

这也是为什么你会看到：

- HBM 参数里有 `2.5ns`
- 脚本却仍然把全局分辨率设成 `Time::NS`

两者并不矛盾，只是模型分成了“内部连续近似”和“外部离散事件”两层。

## 6. 这一层为什么和 Themis 的 batch access 有直接关系

只要看 `CalculateDelay()` 的状态就能知道：

- 同一 row 上连续访问会便宜很多
- 读写混排会有明显切换开销

所以 `BBQ2` 前面做的：

- admission 聚批直写
- swap-out 批写
- 按 row 回拉

不是装饰，而是为了让这套时序模型下的真实代价下降。

换句话说，Themis 在本仓库里强调 batch，不只是为了论文叙述上的 locality，而是为了让 `CalculateDelay()` 算出来的时间真的更小。

## 7. HBM 地址到底是怎么分配的

这一节专门回答：

- block 是什么
- 地址五元组 `pc/bg/bank/row/col` 是什么意思
- 一个包的 block 会怎么分到不同 PC / BG / bank / row / col

### 7.1 `BlockLocation` 就是一个 HBM 地址

头文件里的定义是：

```cpp
struct BlockLocation {
  uint32_t pc;
  uint32_t bg;
  uint32_t bank;
  uint32_t row;
  uint32_t col;

  BlockLocation(uint32_t p, uint32_t g, uint32_t b, uint32_t r, uint32_t c)
    : pc(p), bg(g), bank(b), row(r), col(c) {}
};
```

所以在当前实现中，一个 block 的地址不是一个线性 offset，而是 5 维坐标：

- `pc`
  pseudo-channel
- `bg`
  bank group
- `bank`
  bank
- `row`
  row
- `col`
  row 内第几个 32B block

### 7.2 block 的含义：row 内一个 32B 列块

这一点直接由 `AllocateHBMBlocks()` 决定：

```cpp
const uint32_t blockSize = 32;
uint32_t neededBlocks = (pktSize + blockSize - 1) / blockSize;
neededBlocks = ((neededBlocks + 15) / 16) * 16;
```

所以这里的一个 block 的含义是：

- **32 字节的数据粒度**

而 `m_hbm[...][row][col]` 最后一维 `col` 就是在这个 row 内第几个 32B block。

换句话说：

- 一个 row 有 32 个 `col`
- 一个 `col` 表示 32B
- 所以一个 `(pc, bg, bank, row)` 最多能装 `32 * 32B = 1024B`

### 7.3 一个包先被拆成 block，再在 16 个 PC 间条带化

看这段：

```cpp
std::vector<uint32_t> blocksPerPC(pc_size, neededBlocks / pc_size);
for (uint32_t i = 0; i < neededBlocks % pc_size; ++i) {
  blocksPerPC[i]++;
}
```

这里的行为是：

1. 先算出一个包总共需要多少个 block
2. 再把这些 block 尽量均匀分到所有 PC

因此一个包不会只落在一个 PC 上，而是：

- 先跨 16 个 pseudo-channel 条带化
- 每个 PC 拿到自己那份 block 数 `toAlloc`

### 7.4 对每个 PC，优先尝试“同一 BG + 同一 bank + 同一 row”

对每个 PC，代码先取当前进度指针：

```cpp
uint32_t startBG   = static_cast<uint32_t>(m_pcAllocProgress[static_cast<int>(pc)]) % bg_size;
uint32_t startBank = static_cast<uint32_t>(m_bgAllocProgress[key_bg(pc, startBG)]) % bank_size;
uint32_t startRow  = static_cast<uint32_t>(m_bankAllocProgress[key_bank(pc, startBG, startBank)]) % row_size;

if (try_allocate_row(pc, startBG, startBank, startRow, toAlloc, allocatedBlocks)) {
  continue;
}
```

也就是说，对一个给定的 PC，代码的第一选择是：

- 用当前记录的 `startBG`
- 在该 BG 下用当前记录的 `startBank`
- 在该 bank 下用当前记录的 `startRow`
- 试图把这个 PC 需要的所有 block 一次性塞进这一 row

如果这一 row 放得下，这个 PC 上的分配就结束。

### 7.5 放不下时，扫描顺序是 “先换 BG，再换 bank，再换 row”

如果当前起始 row 不行，代码会这样扫：

```cpp
for (uint32_t bgOff = 1; bgOff < bg_size && !allocated; ++bgOff) {
  uint32_t bg = (startBG + bgOff) % bg_size;

  uint32_t bgStartBank = static_cast<uint32_t>(m_bgAllocProgress[key_bg(pc, bg)]) % bank_size;
  for (uint32_t bankOff = 0; bankOff < bank_size && !allocated; ++bankOff) {
    uint32_t bank = (bgStartBank + bankOff) % bank_size;

    uint32_t bankStartRow = static_cast<uint32_t>(m_bankAllocProgress[key_bank(pc, bg, bank)]) % row_size;
    for (uint32_t rowOff = 0; rowOff < row_size && !allocated; ++rowOff) {
      uint32_t row = (bankStartRow + rowOff) % row_size;

      if (try_allocate_row(pc, bg, bank, row, toAlloc, allocatedBlocks)) {
        allocated = true;
      }
    }
  }
}
```

然后如果还是没找到，最后才回到“原始 `startBG` 下的别的 bank / row”继续试：

```cpp
uint32_t bg = startBG;
...
for (uint32_t bankOff = 0; bankOff < bank_size && !allocated; ++bankOff) {
  ...
  for (uint32_t rowOff = 0; rowOff < row_size && !allocated; ++rowOff) {
    ...
  }
}
```

所以严格地说，它的搜索顺序是：

1. 先试起始 `(BG, bank, row)`
2. 失败后优先切到别的 `BG`
3. 在每个 `BG` 里轮询 `bank`
4. 在每个 `bank` 里轮询 `row`
5. 最后才回头把起始 `BG` 的其他 `bank/row` 扫完

这不是简单的线性地址增长，而是一个带“进度指针”的分层轮询策略。

### 7.6 row 内是怎么分配的

row 内的分配逻辑都在 `try_allocate_row`：

```cpp
std::vector<BlockLocation> temp;
temp.reserve(toAlloc);
for (uint32_t col = 0; col < col_size && temp.size() < toAlloc; ++col) {
  if (!m_hbm[pc][bg][bank][row][col]) {
    temp.emplace_back(pc, bg, bank, row, col);
  }
}
if (temp.size() != toAlloc) return false;
```

这意味着 row 内的规则是：

- 从 `col = 0` 开始顺序扫描
- 只挑空闲的 `col`
- 必须在**同一 row** 内一次性找到 `toAlloc` 个空闲列块
- 如果同一 row 凑不齐，就认为这个 row 不能用，去找别的 row

因此：

- 一个 PC 分到的那部分 block，不会跨多个 row 拆开
- 要么这一 row 一次装下
- 要么换别的 row / bank / bg

### 7.6.1 “按每个包进行分配” 具体是什么意思

这里的意思不是“一个 batch 的所有包先合并成总 block 数，再统一做一次地址分配”，而是：

- batch 里的每个包都会单独调用一次 `AllocateHBMBlocks(pktSize)`
- 每次调用只负责给**这一个包**产生自己的 `BlockLocation` 列表
- 等每个包各自分配完成后，代码才把所有 `locs` 合并成一次 batch 级别的时序请求

这一点从 `FlushHbmWriteBuffer()` 可以直接看出来：

```cpp
for (const auto& data : m_hbmWriteBuffer) {
  FidPid fidpid = std::get<0>(data);
  uint32_t pktSize = std::get<1>(data);

  std::vector<BlockLocation> locs = AllocateHBMBlocks(pktSize);

  if (locs.empty()) {
    ...
  } else {
    successItems.push_back(std::make_pair(data, locs));
    totalBatchBlocks.insert(totalBatchBlocks.end(), locs.begin(), locs.end());
  }
}
```

这段代码的执行顺序是：

1. 先给 batch 中第 1 个包分配地址
2. 再给第 2 个包分配地址
3. 继续处理后面的包
4. 最后把这些包各自得到的 `locs` 拼成 `totalBatchBlocks`

所以当前实现的真实语义是：

- **地址分配按包进行**
- **时序建模按 batch 合并**

这也是为什么前面那个 “480 个 block 如何分到 16 个 PC” 的例子，严格来说只是一个“单次 `AllocateHBMBlocks()` 调用”的解释，而不是当前 admission batch 的真实调用方式。当前真实路径更常见的是：一个 batch 中的每个包分别得到自己的 48 个、64 个或其他数量的 block，然后再统一进入这次 batch 写请求。

### 7.7 分配成功后，进度指针会推进

一旦成功，代码会更新三类进度：

```cpp
m_pcAllocProgress[static_cast<int>(pc)]               = static_cast<int>(bg);
m_bgAllocProgress[key_bg(pc, bg)]                     = static_cast<int>(bank);
m_bankAllocProgress[key_bank(pc, bg, bank)]           = static_cast<int>(row);
```

这说明这些 map 的作用是：

- 记录每个 PC 上次停在哪个 BG
- 记录每个 `(PC, BG)` 上次停在哪个 bank
- 记录每个 `(PC, BG, bank)` 上次停在哪个 row

下一次分配就会从这些位置附近继续找，而不是每次都从 0 开始扫。

### 7.8 如果整个包的 block 没有全部分配成功，会整体回滚

```cpp
if (allocatedBlocks.size() < neededBlocks) {
  for (const auto& blk : allocatedBlocks) {
    m_hbm[blk.pc][blk.bg][blk.bank][blk.row][blk.col] = false;
  }
  allocatedBlocks.clear();
}
```

这意味着分配的语义是：

- **按包原子分配**
- 要么这个包的所有 block 都找到位置
- 要么把已经占掉的位置全部释放，返回失败

所以不会出现“一个包只有一半 block 成功落到 HBM”的中间状态。

## 8. 具体例子：如果一次分配请求需要 480 个 block，16 个 PC 会怎么分

先强调一个实现事实：

- 当前代码里的 `AllocateHBMBlocks(pktSize)` 是**按单个包**调用的
- 不是把一个 10-packet batch 的总 block 数一次性喂进去

所以在真实代码路径中，更常见的是：

- 每个包各自算出自己的 `neededBlocks`
- 然后分别分配
- 最后把多个包的 `BlockLocation` 拼成 `totalBatchBlocks`

下面这个 “480 个 block 怎么分” 是在 **假设一次 `AllocateHBMBlocks()` 调用的 `neededBlocks = 480`** 的前提下解释分配规则。

### 8.1 第一步：先均匀分到 16 个 PC

代码是：

```cpp
std::vector<uint32_t> blocksPerPC(pc_size, neededBlocks / pc_size);
for (uint32_t i = 0; i < neededBlocks % pc_size; ++i) {
  blocksPerPC[i]++;
}
```

如果：

- `neededBlocks = 480`
- `pc_size = 16`

那么：

- `480 / 16 = 30`
- `480 % 16 = 0`

所以结果就是：

- `PC0` 分到 30 个 block
- `PC1` 分到 30 个 block
- ...
- `PC15` 分到 30 个 block

也就是说，**16 个 PC 平均每个拿 30 个 block，没有余数分配问题。**

### 8.2 第二步：对每个 PC，尽量在同一个 row 内放下这 30 个 block

因为一个 row 有 32 个 `col`，每个 `col` 是 1 个 32B block，所以：

- 一个 row 最多放 32 个 block

而每个 PC 只需要放 30 个 block，因此如果目标 row 是空的，那么对某个 PC 来说，代码会把这 30 个 block 全都放进：

- 同一个 `BG`
- 同一个 `bank`
- 同一个 `row`

### 8.3 row 内会如何分配

分配 row 内列号的代码是：

```cpp
for (uint32_t col = 0; col < col_size && temp.size() < toAlloc; ++col) {
  if (!m_hbm[pc][bg][bank][row][col]) {
    temp.emplace_back(pc, bg, bank, row, col);
  }
}
```

如果这个 row 完全空闲，那么某个 PC 上的 30 个 block 通常会拿到：

- `col = 0, 1, 2, ..., 29`

会剩下：

- `col = 30, 31`

两个空槽。

### 8.4 16 个 PC 的最终形态

如果当前所有 PC 的起始指针都指向一个空 row，并且没有碎片，那么这 480 个 block 的结果会是：

- `PC0`：在自己的某个 `(bg, bank, row)` 上占 `col 0..29`
- `PC1`：在自己的某个 `(bg, bank, row)` 上占 `col 0..29`
- ...
- `PC15`：在自己的某个 `(bg, bank, row)` 上占 `col 0..29`

注意这里“同一个 row”是指**每个 PC 自己内部的一个 row**，不是 16 个 PC 共享同一个物理 row 对象。`pc` 不同，本来就是不同的 pseudo-channel 地址空间。

### 8.5 如果起始 row 不是空的，会发生什么

这时 `try_allocate_row()` 仍然会先顺序扫描 `col`，挑出前 30 个空闲位置。

所以可能出现两种情况：

1. 这一 row 里仍然有至少 30 个空闲 `col`
   那就还是放在这一 row，只是 `col` 不一定连续
2. 这一 row 空闲列不到 30 个
   那么整个 row 放弃，代码会去找别的 `row / bank / bg`

关键点是：

- **一个 PC 这一轮要分的 30 个 block 不会拆到两个 row 里**
- 要么单 row 全装下
- 要么换另一个 row 重试

### 8.6 为什么这个例子很适合当前代码

480 个 block 对 16 个 PC 来说正好是每个 PC 30 个 block，而 row 容量是 32 个 block，所以这是非常“顺手”的一种情况：

- 每个 PC 一行就能装下
- 行内还剩 2 个 slot
- 不需要在单个 PC 内跨 row 分裂

因此如果没有碎片，这种 480-block 请求会得到非常好的 row locality。
