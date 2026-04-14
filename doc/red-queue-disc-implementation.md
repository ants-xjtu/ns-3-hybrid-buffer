# ns-3 `RedQueueDisc` 实现详解

本文基于以下源码文件整理，目标是直接对应 ns-3 中 `red-queue-disc` 的真实实现，而不是抽象介绍 RED 论文版本：

- `src/traffic-control/model/red-queue-disc.h`
- `src/traffic-control/model/red-queue-disc.cc`
- `src/traffic-control/model/queue-disc.cc`
- `src/internet/model/ipv4-queue-disc-item.cc`
- `src/internet/model/ipv6-queue-disc-item.cc`
- `src/traffic-control/doc/red.rst`
- `src/traffic-control/test/red-queue-disc-test-suite.cc`

如果只看执行路径，核心调用链是：

`Enqueue()` -> `RedQueueDisc::DoEnqueue()` -> `Estimator()` -> `DropEarly()` -> `CalculatePNew()` / `ModifyP()` -> `QueueDisc::Mark()` 或 `DropBeforeEnqueue()`

下文代码块均为与 RED 算法直接相关的源码摘录，省略了部分无关日志、样板代码或重复配置；每一段后面都给出了原始文件位置，方便回到完整实现继续对照。

## 1. 相关文件和职责

### 1.1 `red-queue-disc.h`

这个头文件定义了 RED 队列规则的外部参数、内部状态以及私有辅助函数。最重要的是三类内容：

- 用户可配置参数：阈值、队列权重、是否启用 ECN、Gentle、ARED 等。
- RED 运行时状态：`m_qAvg`、`m_count`、`m_curMaxP`、`m_idle` 等。
- 核心算法入口：`DoEnqueue()`、`DoDequeue()`、`Estimator()`、`DropEarly()`。

下面是算法相关成员的核心定义。

```cpp
private:
    bool DoEnqueue(Ptr<QueueDiscItem> item) override;
    Ptr<QueueDiscItem> DoDequeue() override;
    Ptr<const QueueDiscItem> DoPeek() override;
    bool CheckConfig() override;
    void InitializeParams() override;

    double Estimator(uint32_t nQueued, uint32_t m, double qAvg, double qW);
    void UpdateMaxP(double newAve);
    void UpdateMaxPFeng(double newAve);
    uint32_t DropEarly(Ptr<QueueDiscItem> item, uint32_t qSize);
    double CalculatePNew();
    double ModifyP(double p, uint32_t size);

    // ** Variables supplied by user
    uint32_t m_meanPktSize;
    uint32_t m_idlePktSize;
    bool m_isWait;
    bool m_isGentle;
    bool m_isARED;
    bool m_isAdaptMaxP;
    double m_minTh;
    double m_maxTh;
    double m_qW;
    double m_lInterm;
    Time m_targetDelay;
    Time m_interval;
    double m_top;
    double m_bottom;
    double m_alpha;
    double m_beta;
    Time m_rtt;
    bool m_isFengAdaptive;
    bool m_isNonlinear;
    double m_b;
    double m_a;
    bool m_isNs1Compat;
    DataRate m_linkBandwidth;
    Time m_linkDelay;
    bool m_useEcn;
    bool m_useHardDrop;

    // ** Variables maintained by RED
    double m_vA;
    double m_vB;
    double m_vC;
    double m_vD;
    double m_curMaxP;
    Time m_lastSet;
    double m_vProb;
    uint32_t m_countBytes;
    uint32_t m_old;
    uint32_t m_idle;
    double m_ptc;
    double m_qAvg;
    uint32_t m_count;
    FengStatus m_fengStatus;
    uint32_t m_cautious;
    Time m_idleTime;

    Ptr<UniformRandomVariable> m_uv;
```

代码位置：`src/traffic-control/model/red-queue-disc.h:209-315`

这些变量里最关键的是：

- `m_minTh` / `m_maxTh`：平均队列长度阈值，不是瞬时队列长度阈值。
- `m_qAvg`：EWMA 平滑后的平均队列长度，是 RED 的判决依据。
- `m_qW`：EWMA 权重，越小越平滑。
- `m_curMaxP`：当前最大早丢概率，默认是 `1 / m_lInterm`。
- `m_count` / `m_countBytes`：自上次随机丢弃/标记以来，经过了多少包/字节。
- `m_idle` / `m_idleTime`：队列是否空闲，以及从何时开始空闲。
- `m_useEcn` / `m_useHardDrop`：决定拥塞信号是“标记”还是“丢包”。

### 1.2 `GetTypeId()` 暴露的外部配置接口

`GetTypeId()` 把 RED 的主要控制参数注册成 ns-3 attribute。核心片段如下：

```cpp
.AddAttribute("MeanPktSize",
              "Average of packet size",
              UintegerValue(500),
              MakeUintegerAccessor(&RedQueueDisc::m_meanPktSize),
              MakeUintegerChecker<uint32_t>())
.AddAttribute("Wait",
              "True for waiting between dropped packets",
              BooleanValue(true),
              MakeBooleanAccessor(&RedQueueDisc::m_isWait),
              MakeBooleanChecker())
.AddAttribute("Gentle",
              "True to increases dropping probability slowly when average queue "
              "exceeds maxthresh",
              BooleanValue(true),
              MakeBooleanAccessor(&RedQueueDisc::m_isGentle),
              MakeBooleanChecker())
.AddAttribute("ARED",
              "True to enable ARED",
              BooleanValue(false),
              MakeBooleanAccessor(&RedQueueDisc::m_isARED),
              MakeBooleanChecker())
.AddAttribute("FengAdaptive",
              "True to enable Feng's Adaptive RED",
              BooleanValue(false),
              MakeBooleanAccessor(&RedQueueDisc::m_isFengAdaptive),
              MakeBooleanChecker())
.AddAttribute("NLRED",
              "True to enable Nonlinear RED",
              BooleanValue(false),
              MakeBooleanAccessor(&RedQueueDisc::m_isNonlinear),
              MakeBooleanChecker())
.AddAttribute("MinTh",
              "Minimum average length threshold in packets/bytes",
              DoubleValue(5),
              MakeDoubleAccessor(&RedQueueDisc::m_minTh),
              MakeDoubleChecker<double>())
.AddAttribute("MaxTh",
              "Maximum average length threshold in packets/bytes",
              DoubleValue(15),
              MakeDoubleAccessor(&RedQueueDisc::m_maxTh),
              MakeDoubleChecker<double>())
.AddAttribute("QW",
              "Queue weight related to the exponential weighted moving average (EWMA)",
              DoubleValue(0.002),
              MakeDoubleAccessor(&RedQueueDisc::m_qW),
              MakeDoubleChecker<double>())
.AddAttribute("LInterm",
              "The maximum probability of dropping a packet",
              DoubleValue(50),
              MakeDoubleAccessor(&RedQueueDisc::m_lInterm),
              MakeDoubleChecker<double>())
.AddAttribute("UseEcn",
              "True to use ECN (packets are marked instead of being dropped)",
              BooleanValue(false),
              MakeBooleanAccessor(&RedQueueDisc::m_useEcn),
              MakeBooleanChecker())
.AddAttribute("UseHardDrop",
              "True to always drop packets above max threshold",
              BooleanValue(true),
              MakeBooleanAccessor(&RedQueueDisc::m_useHardDrop),
              MakeBooleanChecker());
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:83-223`

这里的实现含义是：

- RED 支持按包数或按字节工作。阈值 `MinTh` / `MaxTh` 的单位与 `MaxSize` 的单位一致。
- `Gentle=true` 时，`qAvg > maxTh` 后不会马上把概率钉死到 1，而是继续缓慢升到 1。
- `UseEcn=true` 只是允许“优先尝试标记”；并不保证一定能标记成功，因为还要看包是否 ECN capable。
- `UseHardDrop=true` 表示当平均队列超过最大阈值时，无论是否支持 ECN，都直接丢包。

## 2. RED 的队列和配置前提

`CheckConfig()` 明确了这个队列规则的结构限制：

```cpp
bool
RedQueueDisc::CheckConfig()
{
    if (GetNQueueDiscClasses() > 0)
    {
        NS_LOG_ERROR("RedQueueDisc cannot have classes");
        return false;
    }

    if (GetNPacketFilters() > 0)
    {
        NS_LOG_ERROR("RedQueueDisc cannot have packet filters");
        return false;
    }

    if (GetNInternalQueues() == 0)
    {
        AddInternalQueue(
            CreateObjectWithAttributes<DropTailQueue<QueueDiscItem>>("MaxSize",
                                                                     QueueSizeValue(GetMaxSize())));
    }

    if (GetNInternalQueues() != 1)
    {
        NS_LOG_ERROR("RedQueueDisc needs 1 internal queue");
        return false;
    }

    if ((m_isARED || m_isAdaptMaxP) && m_isFengAdaptive)
    {
        NS_LOG_ERROR("m_isAdaptMaxP and m_isFengAdaptive cannot be simultaneously true");
    }

    return true;
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:858-894`

这说明：

- `RedQueueDisc` 只有一个内部 FIFO 队列。
- 用户不提供内部队列时，默认补一个 `DropTailQueue`。
- RED 的“智能”只发生在入队前的判决阶段，真正存储包的仍然是单队列。
- ARED/AdaptMaxP 与 FengAdaptive 不能同时启用，因为它们都试图动态调整 `m_curMaxP`。

## 3. 阈值设定和初始化

RED 初始化逻辑集中在 `InitializeParams()`。这是理解阈值、队列权重、最大丢弃概率和 Gentle 模式的关键。

```cpp
void
RedQueueDisc::InitializeParams()
{
    m_cautious = 0;
    m_ptc = m_linkBandwidth.GetBitRate() / (8.0 * m_meanPktSize);

    if (m_isARED)
    {
        m_minTh = 0;
        m_maxTh = 0;
        m_qW = 0;
        m_isAdaptMaxP = true;
    }

    if (m_isFengAdaptive)
    {
        m_fengStatus = Above;
    }

    if (m_minTh == 0 && m_maxTh == 0)
    {
        m_minTh = 5.0;
        double targetqueue = m_targetDelay.GetSeconds() * m_ptc;

        if (m_minTh < targetqueue / 2.0)
        {
            m_minTh = targetqueue / 2.0;
        }
        if (GetMaxSize().GetUnit() == QueueSizeUnit::BYTES)
        {
            m_minTh = m_minTh * m_meanPktSize;
        }

        m_maxTh = 3 * m_minTh;
    }

    NS_ASSERT(m_minTh <= m_maxTh);

    m_qAvg = 0.0;
    m_count = 0;
    m_countBytes = 0;
    m_old = 0;
    m_idle = 1;

    double th_diff = (m_maxTh - m_minTh);
    if (th_diff == 0)
    {
        th_diff = 1.0;
    }
    m_vA = 1.0 / th_diff;
    m_curMaxP = 1.0 / m_lInterm;
    m_vB = -m_minTh / th_diff;

    if (m_isGentle)
    {
        m_vC = (1.0 - m_curMaxP) / m_maxTh;
        m_vD = 2.0 * m_curMaxP - 1.0;
    }
    m_idleTime = NanoSeconds(0);

    if (m_qW == 0.0)
    {
        m_qW = 1.0 - std::exp(-1.0 / m_ptc);
    }
    else if (m_qW == -1.0)
    {
        double rtt = 3.0 * (m_linkDelay.GetSeconds() + 1.0 / m_ptc);

        if (rtt < 0.1)
        {
            rtt = 0.1;
        }
        m_qW = 1.0 - std::exp(-1.0 / (10 * rtt * m_ptc));
    }
    else if (m_qW == -2.0)
    {
        m_qW = 1.0 - std::exp(-10.0 / m_ptc);
    }

    if (m_bottom == 0)
    {
        m_bottom = 0.01;
        double bottom1 = (8.0 * m_meanPktSize * m_rtt.GetSeconds()) / m_linkBandwidth.GetBitRate();
        if (bottom1 < m_bottom)
        {
            m_bottom = bottom1;
        }
    }
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:455-569`

### 3.1 阈值是怎么设定的

这段代码把阈值设定分成两种模式。

#### 模式 A：用户显式给定 `MinTh` / `MaxTh`

这是默认模式。构造函数注册的默认值是：

- `MinTh = 5`
- `MaxTh = 15`
- `QW = 0.002`

如果用户自己设了这两个值，RED 直接使用。

#### 模式 B：自动阈值设定

当 `ARED=true` 时，代码会强制：

- `m_minTh = 0`
- `m_maxTh = 0`
- `m_qW = 0`
- `m_isAdaptMaxP = true`

随后进入自动计算分支：

```cpp
m_minTh = 5.0;
double targetqueue = m_targetDelay.GetSeconds() * m_ptc;
if (m_minTh < targetqueue / 2.0)
{
    m_minTh = targetqueue / 2.0;
}
...
m_maxTh = 3 * m_minTh;
```

这里的实际逻辑是：

- 先给 `minTh` 一个基础值 `5.0`。
- 再根据目标排队时延 `targetDelay` 和包发送速率 `m_ptc` 估算目标队列长度：

  `targetqueue = targetDelay * packets_per_second`

- `minTh` 最终取 `max(5, targetqueue / 2)`。
- `maxTh = 3 * minTh`。

如果队列以字节模式工作，还会把 `minTh` 乘上平均包长 `m_meanPktSize`，把单位从“包数”转成“字节数”。

### 3.2 `m_ptc` 是什么

```cpp
m_ptc = m_linkBandwidth.GetBitRate() / (8.0 * m_meanPktSize);
```

它表示“每秒大约能发送多少个平均大小的包”，也就是 packet time constant。后续：

- 估算空闲期中“理论上本该到达/发出的包数”
- 自动设置 `qW`
- 自动设置 `minTh`

都依赖这个量。

### 3.3 线性映射系数怎么来的

```cpp
m_vA = 1.0 / (m_maxTh - m_minTh);
m_vB = -m_minTh / (m_maxTh - m_minTh);
```

这两个系数用于把 `qAvg` 在线性区间 `[minTh, maxTh]` 上映射到 `[0, 1]`：

`m_vA * qAvg + m_vB`

代入边界可得：

- `qAvg = minTh` 时值为 `0`
- `qAvg = maxTh` 时值为 `1`

后面再乘 `m_curMaxP`，就得到 RED 经典的线性早丢概率。

### 3.4 初始最大丢弃概率怎么设

```cpp
m_curMaxP = 1.0 / m_lInterm;
```

默认 `LInterm = 50`，所以：

- 初始 `m_curMaxP = 0.02`

也就是说，在普通 RED 模式下，当 `qAvg` 逼近 `maxTh` 时，基础最大早丢概率是 `2%`。

### 3.5 Gentle 模式怎么设

```cpp
if (m_isGentle)
{
    m_vC = (1.0 - m_curMaxP) / m_maxTh;
    m_vD = 2.0 * m_curMaxP - 1.0;
}
```

Gentle 模式并不是改 `minTh` / `maxTh`，而是改“`qAvg` 超过 `maxTh` 后的概率曲线”。它要构造一个新线段，使得：

- 在 `qAvg = maxTh` 时，概率仍等于 `m_curMaxP`
- 在 `qAvg = 2 * maxTh` 时，概率升到 `1`

这两个系数就是这条线段的斜率和截距。

### 3.6 `qW` 的自动设置

如果用户没有显式设置 `QW`，代码会按不同策略自动给值：

```cpp
if (m_qW == 0.0)
{
    m_qW = 1.0 - std::exp(-1.0 / m_ptc);
}
else if (m_qW == -1.0)
{
    ...
    m_qW = 1.0 - std::exp(-1.0 / (10 * rtt * m_ptc));
}
else if (m_qW == -2.0)
{
    m_qW = 1.0 - std::exp(-10.0 / m_ptc);
}
```

这体现出 ns-3 的实现不是只支持“一个固定论文公式”，而是兼容 ns-2 风格的几种自动权重设定模式。

## 4. 平均队列长度 `qAvg` 如何计算

RED 不看瞬时队列长度，而看 EWMA 平均队列长度。实现如下：

```cpp
double
RedQueueDisc::Estimator(uint32_t nQueued, uint32_t m, double qAvg, double qW)
{
    double newAve = qAvg * std::pow(1.0 - qW, m);
    newAve += qW * nQueued;

    Time now = Simulator::Now();
    if (m_isAdaptMaxP && now > m_lastSet + m_interval)
    {
        UpdateMaxP(newAve);
    }
    else if (m_isFengAdaptive)
    {
        UpdateMaxPFeng(newAve);
    }

    return newAve;
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:631-650`

### 4.1 普通情况下的 EWMA

如果队列不处于空闲衰减状态，那么 `DoEnqueue()` 里传入的是 `m + 1`，其中通常 `m=0`，于是公式等价于：

`newAve = qAvg * (1 - qW) + qW * nQueued`

这就是标准 EWMA。

### 4.2 空闲期是怎么处理的

在 `DoEnqueue()` 开头：

```cpp
uint32_t m = 0;

if (m_idle == 1)
{
    Time now = Simulator::Now();
    if (m_cautious == 3)
    {
        double ptc = m_ptc * m_meanPktSize / m_idlePktSize;
        m = uint32_t(ptc * (now - m_idleTime).GetSeconds());
    }
    else
    {
        m = uint32_t(m_ptc * (now - m_idleTime).GetSeconds());
    }

    m_idle = 0;
}

m_qAvg = Estimator(nQueued, m + 1, m_qAvg, m_qW);
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:346-369`

含义是：

- 当队列之前是空的，重新来包时，不是简单拿旧 `qAvg` 继续算。
- 它先根据空闲持续时间 `now - m_idleTime`，估计这段时间相当于经历了多少个“包时间”。
- 然后用 `(1 - qW)^m` 对旧 `qAvg` 做指数衰减。

这正是 RED 里“空闲期平均队列应衰减”的实现，否则队列刚恢复收包时会错误地保留过大的历史拥塞记忆。

## 5. 入队逻辑：RED 主算法如何判决

`DoEnqueue()` 是整个 RED 的核心。

```cpp
bool
RedQueueDisc::DoEnqueue(Ptr<QueueDiscItem> item)
{
    uint32_t nQueued = GetInternalQueue(0)->GetCurrentSize().GetValue();

    uint32_t m = 0;
    if (m_idle == 1)
    {
        ...
        m_idle = 0;
    }

    m_qAvg = Estimator(nQueued, m + 1, m_qAvg, m_qW);

    m_count++;
    m_countBytes += item->GetSize();

    uint32_t dropType = DTYPE_NONE;
    if (m_qAvg >= m_minTh && nQueued > 1)
    {
        if ((!m_isGentle && m_qAvg >= m_maxTh) || (m_isGentle && m_qAvg >= 2 * m_maxTh))
        {
            dropType = DTYPE_FORCED;
        }
        else if (m_old == 0)
        {
            m_count = 1;
            m_countBytes = item->GetSize();
            m_old = 1;
        }
        else if (DropEarly(item, nQueued))
        {
            dropType = DTYPE_UNFORCED;
        }
    }
    else
    {
        m_vProb = 0.0;
        m_old = 0;
    }

    if (dropType == DTYPE_UNFORCED)
    {
        if (!m_useEcn || !Mark(item, UNFORCED_MARK))
        {
            DropBeforeEnqueue(item, UNFORCED_DROP);
            return false;
        }
    }
    else if (dropType == DTYPE_FORCED)
    {
        if (m_useHardDrop || !m_useEcn || !Mark(item, FORCED_MARK))
        {
            DropBeforeEnqueue(item, FORCED_DROP);
            if (m_isNs1Compat)
            {
                m_count = 0;
                m_countBytes = 0;
            }
            return false;
        }
    }

    bool retval = GetInternalQueue(0)->Enqueue(item);
    return retval;
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:341-446`

### 5.1 先看瞬时队列长度，但决策基于平均队列长度

一开始：

```cpp
uint32_t nQueued = GetInternalQueue(0)->GetCurrentSize().GetValue();
```

这个 `nQueued` 是当前内部队列的瞬时大小。它的单位与队列大小模式一致：

- packet mode 时是包数
- byte mode 时是字节数

但真正决定是否触发 RED 的不是 `nQueued`，而是随后算出的 `m_qAvg`。

### 5.2 什么时候进入 RED 判决区间

```cpp
if (m_qAvg >= m_minTh && nQueued > 1)
```

两个条件同时满足才进入 RED 的主动控制区：

- `m_qAvg >= m_minTh`
- 瞬时队列里至少不止一个包

这表示 ns-3 这里不仅要求“平均队列达到最小阈值”，还避免在几乎空队列的情况下触发 RED。

### 5.3 强制丢弃阈值

```cpp
if ((!m_isGentle && m_qAvg >= m_maxTh) || (m_isGentle && m_qAvg >= 2 * m_maxTh))
{
    dropType = DTYPE_FORCED;
}
```

这段非常关键。

#### 非 Gentle 模式

- 一旦 `qAvg >= maxTh`，直接进入 `DTYPE_FORCED`。
- 后面如果没走 ECN 标记，就会立即丢包。

#### Gentle 模式

- `maxTh <= qAvg < 2 * maxTh` 仍然不算“forced drop 区”。
- 这时仍然走概率曲线，只不过概率会从 `m_curMaxP` 继续线性增到 `1`。
- 只有 `qAvg >= 2 * maxTh` 才进入 `DTYPE_FORCED`。

所以 Gentle 模式本质上是把“超过 `maxTh` 就必丢”的硬切换改成一段缓冲区。

### 5.4 `m_old` 的作用：刚越过 `minTh` 时不立刻随机丢

```cpp
else if (m_old == 0)
{
    m_count = 1;
    m_countBytes = item->GetSize();
    m_old = 1;
}
```

当平均队列第一次从阈值下方进入阈值上方时，代码不马上调用 `DropEarly()`，而是：

- 把计数器重置到当前包
- 只记录“已经进入 RED 区间”

这对应源码注释里的意思：刚穿越 `minTh`，先建立计数基准，再从后续包开始施加随机早丢/早标记。

### 5.5 RED 决策完之后，为什么可能还是入队成功

因为 `dropType` 只有在以下两种情况下才非零：

- `DTYPE_UNFORCED`：概率性早丢/早标记
- `DTYPE_FORCED`：超过最大阈值后的强制动作

如果：

- `qAvg < minTh`
- 或者刚刚首次越过 `minTh`
- 或者概率抽样没命中

那么最后仍然执行：

```cpp
GetInternalQueue(0)->Enqueue(item);
```

这说明 RED 的工作位置是“入队门口”，而不是后台异步扫描队列。

## 6. 早丢概率是怎么计算的

### 6.1 第一步：计算基础概率 `p`

核心函数：

```cpp
double
RedQueueDisc::CalculatePNew()
{
    double p;

    if (m_isGentle && m_qAvg >= m_maxTh)
    {
        p = m_vC * m_qAvg + m_vD;
    }
    else if (!m_isGentle && m_qAvg >= m_maxTh)
    {
        p = 1.0;
    }
    else
    {
        p = m_vA * m_qAvg + m_vB;

        if (m_isNonlinear)
        {
            p *= p * 1.5;
        }

        p *= m_curMaxP;
    }

    if (p > 1.0)
    {
        p = 1.0;
    }

    return p;
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:715-759`

#### 区间 1：`qAvg < minTh`

这个区间根本不会调用 `DropEarly()`，所以概率相当于 0。

#### 区间 2：`minTh <= qAvg < maxTh`

```cpp
p = (m_vA * m_qAvg + m_vB) * m_curMaxP;
```

也就是：

- 先把 `qAvg` 从 `[minTh, maxTh]` 线性映射到 `[0, 1]`
- 再乘以 `m_curMaxP`

因此：

- `qAvg = minTh` 时，`p = 0`
- `qAvg = maxTh` 时，`p = m_curMaxP`

这就是经典 RED 的线性概率曲线。

#### 区间 3：`qAvg >= maxTh`

分两种：

- `Gentle=false`：直接 `p = 1.0`
- `Gentle=true`：`p = m_vC * m_qAvg + m_vD`，在 `[maxTh, 2*maxTh]` 上从 `m_curMaxP` 线性升到 1

### 6.2 NLRED 如何影响概率

```cpp
if (m_isNonlinear)
{
    p *= p * 1.5;
}
```

这一步发生在线性区间内部，也就是还没有乘 `m_curMaxP` 之前。它把原本线性的归一化值替换成近似二次曲线：

- 低负载下增长更慢
- 高负载下增长更快

所以 NLRED 的效果是“轻载更温和，重载更激进”。

### 6.3 第二步：把基础概率修正成最终丢弃概率

RED 不是直接拿 `p` 和随机数比较，而是进一步经过 `ModifyP()`：

```cpp
double
RedQueueDisc::ModifyP(double p, uint32_t size)
{
    double count1 = (double)m_count;

    if (GetMaxSize().GetUnit() == QueueSizeUnit::BYTES)
    {
        count1 = (double)(m_countBytes / m_meanPktSize);
    }

    if (m_isWait)
    {
        if (count1 * p < 1.0)
        {
            p = 0.0;
        }
        else if (count1 * p < 2.0)
        {
            p /= (2.0 - count1 * p);
        }
        else
        {
            p = 1.0;
        }
    }
    else
    {
        if (count1 * p < 1.0)
        {
            p /= (1.0 - count1 * p);
        }
        else
        {
            p = 1.0;
        }
    }

    if ((GetMaxSize().GetUnit() == QueueSizeUnit::BYTES) && (p < 1.0))
    {
        p = (p * size) / m_meanPktSize;
    }

    if (p > 1.0)
    {
        p = 1.0;
    }

    return p;
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:761-810`

#### `m_count` / `m_countBytes`

这两个量记录“自上次随机丢弃/标记以来已经通过了多少业务量”。目的是把丢弃事件尽量分散，避免两个过近的包连续被随机打掉。

#### `Wait=true`

这是默认模式。它保证在一定间隔内不连续触发随机丢弃。最关键的是：

```cpp
if (count1 * p < 1.0)
{
    p = 0.0;
}
```

也就是说，如果“自上次丢弃后累计的包数”还不够大，那么当前包根本不会被随机丢弃。

#### `Wait=false`

则采用经典的概率修正：

```cpp
p /= (1.0 - count1 * p);
```

这使得长期平均丢弃间隔满足 RED 的设计目标。

#### 字节模式下还会按包大小缩放

```cpp
if ((GetMaxSize().GetUnit() == QueueSizeUnit::BYTES) && (p < 1.0))
{
    p = (p * size) / m_meanPktSize;
}
```

这一步使大包有更高的被随机处理概率，避免 byte mode 下不同包长造成不公平。

## 7. 随机早丢/早标记的最终触发

有了最终概率后，`DropEarly()` 再决定当前包是否命中：

```cpp
uint32_t
RedQueueDisc::DropEarly(Ptr<QueueDiscItem> item, uint32_t qSize)
{
    double prob1 = CalculatePNew();
    m_vProb = ModifyP(prob1, item->GetSize());

    if (m_cautious == 1)
    {
        double pkts = m_ptc * 0.05;
        double fraction = std::pow((1 - m_qW), pkts);

        if ((double)qSize < fraction * m_qAvg)
        {
            return 0;
        }
    }

    double u = m_uv->GetValue();

    if (m_cautious == 2)
    {
        double pkts = m_ptc * 0.05;
        double fraction = std::pow((1 - m_qW), pkts);
        double ratio = qSize / (fraction * m_qAvg);

        if (ratio < 1.0)
        {
            u *= 1.0 / ratio;
        }
    }

    if (u <= m_vProb)
    {
        m_count = 0;
        m_countBytes = 0;
        return 1;
    }

    return 0;
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:655-713`

### 7.1 普通模式的逻辑

普通情况下逻辑就是：

1. 计算基础概率 `prob1`
2. 计算修正概率 `m_vProb`
3. 取一个 `[0,1)` 均匀随机数 `u`
4. 如果 `u <= m_vProb`，则触发一个“RED 动作”

这里返回值 `1` 不表示“一定丢包”，而是表示“这个包命中了 RED 的早期拥塞处理动作”。后续是丢弃还是标记，还要交给 `DoEnqueue()` 根据 ECN 设置判断。

### 7.2 `m_cautious`

实现里保留了两个实验分支：

- `m_cautious == 1`：如果瞬时队列明显低于平均队列，则不触发早丢
- `m_cautious == 2`：如果瞬时队列明显低于平均队列，则下调随机命中概率

但在 `InitializeParams()` 中它被固定为 `0`：

```cpp
m_cautious = 0;
```

所以默认运行中这两个分支不会生效。

## 8. ECN 标记是怎么实现的

ECN 是这份实现里最容易被误读的部分，因为 RED 本身并不直接改 IP 头，而是通过基类接口委托。

### 8.1 RED 在什么地方决定“标记还是丢弃”

`DoEnqueue()` 中有两段分支。

#### 概率区间命中时

```cpp
if (dropType == DTYPE_UNFORCED)
{
    if (!m_useEcn || !Mark(item, UNFORCED_MARK))
    {
        DropBeforeEnqueue(item, UNFORCED_DROP);
        return false;
    }
}
```

含义：

- 如果 `UseEcn=false`，直接丢。
- 如果 `UseEcn=true`，先尝试 `Mark(item, UNFORCED_MARK)`。
- 标记失败时仍然会退回丢包。

#### 强制区间命中时

```cpp
else if (dropType == DTYPE_FORCED)
{
    if (m_useHardDrop || !m_useEcn || !Mark(item, FORCED_MARK))
    {
        DropBeforeEnqueue(item, FORCED_DROP);
        ...
        return false;
    }
}
```

含义更细：

- `UseHardDrop=true`：无论 ECN 是否启用，一律丢。
- `UseHardDrop=false` 且 `UseEcn=true`：先尝试标记。
- 标记失败仍然丢。

这与 `src/traffic-control/doc/red.rst` 的说明一致：

- `minTh <= qAvg < maxTh`：ECN 模式下优先标记
- `qAvg > maxTh`：只有 `UseHardDrop=false` 时才尝试标记

### 8.2 `QueueDisc::Mark()` 实际做了什么

RED 调用的不是 IP 头专用函数，而是队列规则基类方法：

```cpp
bool
QueueDisc::Mark(Ptr<QueueDiscItem> item, const char* reason)
{
    bool retval = item->Mark();

    if (!retval)
    {
        return false;
    }

    m_stats.nTotalMarkedPackets++;
    m_stats.nTotalMarkedBytes += item->GetSize();

    std::map<std::string, uint32_t>::iterator itp = m_stats.nMarkedPackets.find(reason);
    if (itp != m_stats.nMarkedPackets.end())
    {
        itp->second++;
    }
    else
    {
        m_stats.nMarkedPackets[reason] = 1;
    }

    std::map<std::string, uint64_t>::iterator itb = m_stats.nMarkedBytes.find(reason);
    if (itb != m_stats.nMarkedBytes.end())
    {
        itb->second += item->GetSize();
    }
    else
    {
        m_stats.nMarkedBytes[reason] = item->GetSize();
    }

    m_traceMark(item, reason);
    return true;
}
```

代码位置：`src/traffic-control/model/queue-disc.cc:817-857`

这里要注意两点：

- 真正决定能否标记成功的是 `item->Mark()`。
- `QueueDisc::Mark()` 只负责调用它，并在成功后更新统计和 trace。

因此 traffic-control 模块本身并不依赖 IPv4/IPv6 头的具体格式。

### 8.3 IPv4/IPv6 包是如何被真正标记成 CE 的

IPv4 的 `QueueDiscItem::Mark()` 实现如下：

```cpp
bool
Ipv4QueueDiscItem::Mark()
{
    if (!m_headerAdded && m_header.GetEcn() != Ipv4Header::ECN_NotECT)
    {
        m_header.SetEcn(Ipv4Header::ECN_CE);
        return true;
    }
    return false;
}
```

代码位置：`src/internet/model/ipv4-queue-disc-item.cc:89-99`

IPv6 对应实现：

```cpp
bool
Ipv6QueueDiscItem::Mark()
{
    if (!m_headerAdded && m_header.GetEcn() != Ipv6Header::ECN_NotECT)
    {
        m_header.SetEcn(Ipv6Header::ECN_CE);
        return true;
    }
    return false;
}
```

代码位置：`src/internet/model/ipv6-queue-disc-item.cc:89-99`

这段代码精确说明了 RED 的 ECN 标记前提：

- 包头还没被真正压回 packet：`!m_headerAdded`
- 原始 ECN 字段不是 `NotECT`

也就是说，只有 ECT(0)/ECT(1) 包可以被改成 CE。Not-ECT 的包无法被标记，RED 会回退成丢包。

### 8.4 测试文件如何验证 ECN 行为

`red-queue-disc-test-suite.cc` 里专门做了三组对照：

#### 用例 8：队列支持 ECN，但包不具备 ECN 能力

```cpp
queue->SetAttributeFailSafe("UseEcn", BooleanValue(true));
...
Enqueue(queue, pktSize, 300, false);
...
NS_TEST_ASSERT_MSG_NE(st.GetNDroppedPackets(RedQueueDisc::UNFORCED_DROP), 0, ...);
NS_TEST_ASSERT_MSG_EQ(st.GetNMarkedPackets(RedQueueDisc::UNFORCED_MARK), 0, ...);
```

代码位置：`src/traffic-control/test/red-queue-disc-test-suite.cc:395-430`

结果是：

- 有 `UNFORCED_DROP`
- 没有 `UNFORCED_MARK`

说明标记失败后会退回丢包。

#### 用例 9：包具备 ECN 能力，但 RED 没开 ECN

```cpp
queue->SetAttributeFailSafe("UseEcn", BooleanValue(false));
...
Enqueue(queue, pktSize, 300, true);
...
NS_TEST_ASSERT_MSG_NE(st.GetNDroppedPackets(RedQueueDisc::UNFORCED_DROP), 0, ...);
NS_TEST_ASSERT_MSG_EQ(st.GetNMarkedPackets(RedQueueDisc::UNFORCED_MARK), 0, ...);
```

代码位置：`src/traffic-control/test/red-queue-disc-test-suite.cc:432-465`

结果仍然是直接丢，不标记。

#### 用例 10：包具备 ECN 能力，RED 也开启 ECN

```cpp
queue->SetAttributeFailSafe("UseEcn", BooleanValue(true));
...
Enqueue(queue, pktSize, 300, true);
...
NS_TEST_ASSERT_MSG_EQ(st.GetNDroppedPackets(RedQueueDisc::UNFORCED_DROP), 0, ...);
NS_TEST_ASSERT_MSG_NE(st.GetNMarkedPackets(RedQueueDisc::UNFORCED_MARK), 0, ...);
```

代码位置：`src/traffic-control/test/red-queue-disc-test-suite.cc:467-500`

结果是：

- 没有 `UNFORCED_DROP`
- 有 `UNFORCED_MARK`

这与 `DoEnqueue()` 的实现完全对应。

## 9. 出队逻辑：RED 在 `DoDequeue()` 中做了什么

RED 的主动拥塞控制主要发生在入队时。`DoDequeue()` 本身很简单：

```cpp
Ptr<QueueDiscItem>
RedQueueDisc::DoDequeue()
{
    if (GetInternalQueue(0)->IsEmpty())
    {
        m_idle = 1;
        m_idleTime = Simulator::Now();
        return nullptr;
    }
    else
    {
        m_idle = 0;
        Ptr<QueueDiscItem> item = GetInternalQueue(0)->Dequeue();
        return item;
    }
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:813-837`

这说明：

- 出队时不重新计算 `qAvg`
- 出队时不做拥塞判决
- 出队时唯一与 RED 算法直接相关的动作，是在队列空掉时设置：
  - `m_idle = 1`
  - `m_idleTime = now`

这样下一次入队时，`DoEnqueue()` 才能把空闲期纳入 `qAvg` 的衰减计算。

所以在 ns-3 里，RED 不是“出队整形器”，而是“入队阶段的主动队列管理器”。

## 10. ARED 和 Feng Adaptive 是如何接入主路径的

虽然本文重点是经典 RED，但这份实现里几个变种都挂在同一条主路径上。

### 10.1 ARED / AdaptMaxP

`Estimator()` 中：

```cpp
if (m_isAdaptMaxP && now > m_lastSet + m_interval)
{
    UpdateMaxP(newAve);
}
```

`UpdateMaxP()` 如下：

```cpp
void
RedQueueDisc::UpdateMaxP(double newAve)
{
    Time now = Simulator::Now();
    double m_part = 0.4 * (m_maxTh - m_minTh);
    if (newAve < m_minTh + m_part && m_curMaxP > m_bottom)
    {
        m_curMaxP = m_curMaxP * m_beta;
        m_lastSet = now;
    }
    else if (newAve > m_maxTh - m_part && m_top > m_curMaxP)
    {
        double alpha = m_alpha;
        if (alpha > 0.25 * m_curMaxP)
        {
            alpha = 0.25 * m_curMaxP;
        }
        m_curMaxP = m_curMaxP + alpha;
        m_lastSet = now;
    }
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:603-629`

它的本质是动态调节 `m_curMaxP`：

- 平均队列偏低：减小 `m_curMaxP`，让 RED 更温和
- 平均队列偏高：增大 `m_curMaxP`，让 RED 更积极

这样 `CalculatePNew()` 同样的线性公式，最终会得到更大或更小的早丢概率。

### 10.2 Feng's Adaptive RED

`Estimator()` 中另一个分支：

```cpp
else if (m_isFengAdaptive)
{
    UpdateMaxPFeng(newAve);
}
```

实现如下：

```cpp
void
RedQueueDisc::UpdateMaxPFeng(double newAve)
{
    if (m_minTh < newAve && newAve < m_maxTh)
    {
        m_fengStatus = Between;
    }
    else if (newAve < m_minTh && m_fengStatus != Below)
    {
        m_fengStatus = Below;
        m_curMaxP = m_curMaxP / m_a;
    }
    else if (newAve > m_maxTh && m_fengStatus != Above)
    {
        m_fengStatus = Above;
        m_curMaxP = m_curMaxP * m_b;
    }
}
```

代码位置：`src/traffic-control/model/red-queue-disc.cc:579-601`

与 ARED 相比，FengAdaptive 也是调 `m_curMaxP`，但方式更简单：

- 低于 `minTh` 时按 `1/a` 缩小
- 高于 `maxTh` 时按 `b` 放大

主判决流程不变，变的是概率曲线的最高点。

## 11. 用一句话概括 ns-3 里的 RED 实现

这份实现可以概括为：

1. 进入包时读取瞬时队列长度 `nQueued`
2. 若队列之前空闲过，先按空闲时间对历史 `qAvg` 做指数衰减
3. 用 EWMA 更新平均队列 `m_qAvg`
4. 根据 `m_qAvg` 与 `minTh` / `maxTh` 的关系确定当前处于：
   - 无动作区
   - 线性早丢区
   - Gentle 扩展区
   - 强制处理区
5. 在线性区或 Gentle 区内，计算基础概率 `p`
6. 用 `m_count` / `m_countBytes` 修正成最终命中概率 `m_vProb`
7. 随机抽样命中后：
   - 若 `UseEcn=true` 且包支持 ECN，则标记 CE
   - 否则丢包
8. 若没有触发丢弃/标记，则把包放入内部 FIFO 队列
9. 出队时只负责在队列清空时记下空闲开始时间

## 12. 结论

从源码看，ns-3 的 `RedQueueDisc` 有几个非常明确的实现特征：

- 它是“基于平均队列长度”的 AQM，不直接用瞬时队列长度决策。
- 主要算法都在入队路径，出队路径只负责维护空闲状态。
- `minTh` / `maxTh` 的单位与队列模式一致，可为包数也可为字节数。
- `Gentle`、`ARED`、`FengAdaptive`、`NLRED` 本质上都是对“概率曲线”或 `m_curMaxP` 的扩展，不改主框架。
- ECN 不是 RED 自己改 IP 头，而是 RED 请求 `QueueDiscItem` 去做标记；标记失败时自动退回丢包。

如果后续需要，我可以继续把这份文档再扩展成两种版本：

- 面向论文/汇报的“算法流程图版”
- 面向调参的“每个 attribute 对行为影响版”
