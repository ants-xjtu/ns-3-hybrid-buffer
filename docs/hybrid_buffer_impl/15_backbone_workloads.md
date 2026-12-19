# 15. Backbone workload：BRAIN Traffic Matrix 与 PCAP Trace

本章说明两条 backbone workload 如何把外部流量数据转换成单交换机星型拓扑上的
UDP 负载。重点是流量语义、映射关系和实验边界，而不是函数或类的实现细节。

本文聚焦两种配置：

- Traffic Matrix：BRAIN 数据集的 `group_weighted` 模式。
- PCAP Trace：`prefix-ecmp` 目的端映射模式。

## 1. 共同的实验抽象

两条路径最终都运行在一个中心交换机和若干 host 组成的星型拓扑上。矩阵行列或
trace 中的端口编号都是逻辑端口；每个逻辑端口同时对应一个发送 host、一个接收
host，以及交换机上的一个 ingress/egress 端口。

它们都采用“先离线整形，再运行仿真”的两阶段结构：

| 阶段 | Traffic Matrix | PCAP Trace |
| --- | --- | --- |
| 原始数据 | SNDlib OD 需求快照 | 抓包中的时间、地址、五元组和帧长 |
| 离线转换 | 选择 epoch、缩放负载、映射逻辑端口 | 解析抓包、映射端口、分箱、抽样和缩放 |
| 仿真输入 | 多 epoch 的 Gbps 矩阵 | 每个源端口一个“时间 × 目的端口字节数”CSV |
| 仿真流量单元 | 每个非零 OD 的有限大小 UDP 流 | 每个非零 `(源, 目的, 时间箱)` 的有限大小 UDP 流 |

因此，两者都不是对外部数据的原样网络重放。外部数据决定流量的空间分布、总量和
部分时间结构，仿真层再用统一的 UDP application、链路速率、MTU 和 buffer 配置
重建可比较的 workload。相同的中间输入会被所有 buffer-management 算法复用，避免
算法间比较混入不同的流量样本。

## 2. BRAIN Traffic Matrix

### 2.1 原始场景

BRAIN 输入目录包含按时间命名的 SNDlib XML demand matrix。每个文件是一张有向
OD 快照：节点集合定义矩阵坐标，`source -> target` demand 定义非对角项，XML
中的 granularity 描述原始快照覆盖的现实时间。

仓库中的 BRAIN 快照声明 161 个节点。标准 runner 只保留名称以数字结尾的节点，
得到 152 个 traffic host；涉及其余 9 个无数字后缀节点的 demand 不进入 workload。
保留的 host 可按名称的字母前缀分成 9 个机构组：

| 前缀 | host 数 | 前缀 | host 数 | 前缀 | host 数 |
| --- | ---: | --- | ---: | --- | ---: |
| ADH | 13 | CVK | 18 | HTW | 13 |
| HU | 18 | SPK | 18 | TU | 18 |
| UP | 10 | WIAS | 11 | ZIB | 33 |

节点会采用稳定的自然顺序排列，因此不同 XML 快照中的同一个矩阵坐标保持相同含义。
自环 demand 被清零。原始 demand 的绝对时间尺度不会直接带入微秒级仿真；它首先
提供 OD 相对结构，随后由目标 switch load 和仿真 epoch 时长重新解释。

### 2.2 Epoch 选择和时间压缩

The default BRAIN run reads one [prepared matrix per load](../../examples/hybrid-buffer/star-sim-backbone-tests/matrices/brain-201209/).
Each matrix sums the 720 hourly snapshots from September 2012 before mapping
and scaling the demands to a single 400 µs epoch. Every policy uses the same
matrix at a given load.

To repeat the offline conversion, specify the first XML snapshot with
`--epoch-xml`, supply a selection with `--epoch-selection-file`, or use
`--epoch-seed` for random selection. The runner shares the selection across loads.

### 2.3 `group_weighted` 的目标

直接把 152 个 BRAIN host 一一映射到交换机端口，会把机构规模和端口数绑定。
`group_weighted` 改为保留“前缀组之间以及组内部的流量块”，再把这些流量块投影到
可配置数量的逻辑端口。这样可以改变星型拓扑端口数，同时保留 BRAIN 的机构级热点、
方向性和组内通信。

这里的 group 是 host 名称去掉末尾数字后的前缀，而 weighted 表示每个组得到的端口
配额及每个组间流量块都受原始 demand 权重约束。它不是把各组均匀化，也不是简单地
按 host 数量做 round-robin。

### 2.4 稳定的 group-to-port 映射

端口配额只计算一次，并供本次转换中的所有 epoch 复用。分配遵循三类约束：

1. 每个前缀组至少获得一个逻辑端口。
2. 只要任一 epoch 存在正的组内流量，该组至少需要两个端口，避免组内流量落到
   矩阵对角线。
3. 根据所有 epoch 中该组最大的缩放后发送需求，预留足够的端口，使组的总发送量
   不超过这些端口的合计 line-rate 容量。

满足硬下界后，剩余端口按各组的原始 host 数量用确定性的最大余数法分配。输出的
`group-port-map.csv` 记录逻辑端口、前缀组和组内端口序号。映射不依赖某个 epoch
的即时热点，因此同一个逻辑端口在一次转换的全部 epoch 以及同 load 的不同 BM
运行中具有稳定的组语义。不同 load 会分别计算容量下界，端口配额不承诺完全相同。

如果目标端口数少于前缀组数，或者不能满足组内流量与 source-capacity 的硬下界，
转换会失败，而不会静默丢弃需求。

### 2.5 每个 epoch 如何生成逻辑矩阵

每个 epoch 按以下高层步骤生成：

1. 清除原始自环，并把 152 × 152 的 raw OD 汇总成 9 × 9 的前缀组流量块。
2. 按统一比例缩放，使矩阵总发送速率达到
   `目标负载比例 × 逻辑端口数 × 每端口线速率`。
3. 对每个 source group，把其总发送量平均成该组每个逻辑 source port 的 soft cap。
   端口配额已保证 soft cap 不高于物理线速率。
4. 在不改变每个“源前缀 -> 目的前缀”流量块总量的前提下，把流量确定性地映射到
   source/destination 逻辑端口。

默认的 `direct` 映射保留 raw OD 身份。每个原始 `source host -> destination host`
需求先按流量从小到大处理，并优先完整放到由该 OD 稳定哈希得到的 source port；
如果首选端口剩余 soft-cap 不足，才在同一 source group 内按稳定顺序拆分。随后，
source 前缀与 raw OD 一起决定 destination group 内的一个逻辑目的端口。对于组内
通信，目的候选集合会排除当前 source port，从而保持矩阵对角线为零。

`direct-no-source-prefix` 保留上述 source-port 选择、处理顺序、soft-cap 和 spill
逻辑，只把 destination-port 哈希从“source 前缀、source 节点名、destination 节点名”
改为“source 节点名、destination 节点名”。它的 spill 端口顺序使用
`sourceNode|destinationNode|sourcePort`，既不包含字面量 `spill`，也不包含
`sourcePrefix`；`direct` 仍使用 `spill|sourceNode|destinationNode|sourcePort`。
BRAIN 的完整 source 节点名已经包含前缀，因此新模式仍是 source-aware 的 raw-OD 映射；
但哈希材料变化会重新排列具体目的端口和 spill 顺序，所以它使用独立 mapping version v2
和 matrix cache，不能与 `direct` 的逐端口结果视为相同。

新增的 `direct-source-prefix` 是第三种 direct 变体；原有的 `direct`、
`direct-no-source-prefix` 和 `buckets` 三种模式保持原有行为。该模式保留 `direct` 的
raw OD 处理顺序、每个 source group 的 soft-cap，以及首选 source port 放不下时只在
同一 source group 内 spill 的规则。它在选择首选 source port 时显式加入 source prefix，
使用 `sourcePrefix|sourceNode|destinationNode` 作为稳定哈希键；spill 的端口顺序仍由
`sourcePrefix|sourceNode|destinationNode|sourcePort` 决定，只去掉原有的 `spill` 用途标签。
已有的 `direct` 仍使用 `spill|sourceNode|destinationNode|sourcePort`；
`direct-no-source-prefix` 使用其独立的无 prefix、无用途标签 spill 键，二者的既有 spill
行为不受该模式影响。目的端口则沿用 `direct` 的 `sourcePrefix|sourceNode|destinationNode`
哈希键，组内通信仍排除当前 source port 以保持矩阵对角线为零。

对 BRAIN 而言，完整的 source node 名称（例如 `HU4`）本身已经包含 `HU` 这一前缀，
所以新增字段通常不会提供新的节点身份信息，主要效果是得到另一套确定性的 source-port
排列。它不改变 source group 的容量约束，也不意味着更好的负载均衡，更不会允许 OD
跨越 prefix group spill。由于 spill 哈希键也发生变化，该模式的 mapping version 更新为
v2，并在 matrix cache 和 result feature 目录中使用 `direct-source-prefix` 后缀；已有三种
模式的缓存和结果不被覆盖。

可选的 `buckets` 映射不保留单条 raw OD 的身份。它先把一个组间流量块均分到该组
的 source ports，再切成固定数量的虚拟 bucket，哈希到 destination group 的端口。
bucket 数越多，组内目的分布越细；但该参数不改变组间总量。

转换后的矩阵保证：

- 总发送速率等于目标 switch load。
- 每个 source port 的行和不超过 line rate。
- 同一 source group 内各逻辑端口的行和相同。
- 每个源前缀到目的前缀的流量块总量与缩放后的 BRAIN 块一致。
- 对角线为零。
- destination 列和不做容量截断，因此原始热点或哈希碰撞可以形成 oversubscription
  和 incast；这正是该 workload 用来施压共享 buffer 的部分。

### 2.6 从矩阵到仿真 UDP 流

离线输出记录逻辑端口数、每端口速率、epoch 数、仿真 epoch 时长、矩阵模式，以及
每个 epoch 的 Gbps 矩阵。仿真入口会再次检查矩阵维度、非负值、零对角线和 source
行容量；`group_weighted` 允许 destination 列超过线速率。

当前 runner 将 `--epochs-per-output` 固定为 1（传入其他值会直接报错），因此每个
转换文件只包含一个 epoch，并把选中的文件拼接、重编号为一个 sampled matrix；这个
拼接步骤不再求和或缩放矩阵。随后，
`star-sim-backbone-matrix` 的运行语义不是逐 epoch 切换 OnOff 速率，而是：对每个
非零逻辑 OD，累加它在全部 sampled epochs 中的 `rate × duration`，得到该 OD 的
目标 wire bytes；然后创建一条以 source ingress line rate 发送、由目标字节数终止的
UDP 流。也就是说，矩阵决定每条流的体量，source 链路决定瞬时发送速率。

默认 `random` 起始模式为每个 destination 抽取一个有界指数偏移，并让指向该
destination 的所有 source 流共享该偏移，因此会保留明显的 destination-oriented
并发。`zero` 让所有流立即开始；`load-aware` 把负载未占用的时间预算转换为同一
destination 内的累计流间隔；`load-aware-incast` 则为一个 destination 的整批流
选择一个能够在 traffic window 内排空的共同起点。

仿真 host 数以转换后矩阵的逻辑端口数为准。标准 runner 还会把矩阵的 port rate
显式传给场景；Topology YAML 继续提供 link delay、MTU、TrafficManager、SRAM/DRAM
和 queue 等实验配置。仿真终止时间是在最后一个 epoch 后增加 drain guard，让已
注入的数据有机会排空。

## 3. PCAP Trace 与 `prefix-ecmp`

### 3.1 抓包预处理的边界

PCAP 路径先把原始抓包转换成按时间排序的 packet CSV。解析器接受 classic PCAP
和 Ethernet link type，识别普通 Ethernet、VLAN/QinQ 后的 IPv4/IPv6，以及直接
承载的 TCP/UDP。每条保留记录包含原始帧长、时间戳、源/目的 IP、源/目的 transport
port 和 IP protocol。无法识别或不是 TCP/UDP 的帧不会进入 workload。

帧长取 PCAP record 的原始线上长度，而不是实际截获长度。时间在端口映射前转换为
整数微秒，纳秒 PCAP 的亚微秒部分会被截去。IPv6 extension header 不会被逐层解析，
因此只有 TCP/UDP 直接出现在 IPv6 `next_header` 时才会保留。

packet CSV 是保留五元组信息的中间层。下一层把数据聚合为固定时间箱：每行是一个
`time_us`，各列是映射到某个逻辑 destination port 的总字节数。只有在
`source-destination` 模式下，后续抽样还会重新读取 packet CSV，用源 IP 恢复真实的
逻辑 source port；`destination-only` 模式只是把不同时间片分配给各 source trace，
不代表抓包中的真实 SIP-to-DIP 关系。因此，研究 prefix-ECMP 的 OD 行为时应使用
`source-destination` 模式。

### 3.2 `prefix-ecmp` 的两级目的端映射

在 `source-destination + prefix-ecmp` 下，source 与 destination 使用不同的映射：

- source port：完整 source IP 稳定哈希到全部逻辑端口。
- destination 第一级：把 IPv4 destination 归并到 `/24`，IPv6 destination 归并到
  `/48`；该 prefix 通过 rendezvous-style 排名从全部端口中选择 Top-K 候选集合。
- destination 第二级：完整五元组在该 prefix 的 K 个候选端口中再选择一个成员。

默认 ECMP width 是 8，且必须在 1 到逻辑端口总数之间。相同 destination prefix
总是看到相同候选集合；不同 prefix 的集合可以重叠。未启用 time slicing 时，同一
五元组始终选择同一个成员，因此不会在一个流内部逐包喷洒。

这个两级映射模拟的是“prefix 先决定可达 egress 集合，ECMP 再在集合内按流选择”
的负载形状。星型仿真本身没有多跳 path，也不会在运行时重新执行真实路由协议；
映射已经在离线阶段折叠成最终的逻辑 destination port。

可选 hash time slice 会按“相对抓包首条保留记录的时间 / slice 时长”为五元组哈希加入时间片
编号。它不改变 prefix 的 Top-K 候选集合，只允许同一五元组在不同时间片重新选择
候选成员。source IP 的端口映射也会加入同一时间片编号。因此启用它后，逻辑 source
和 destination 都可能跨时间片变化；它表达的是周期性重哈希，而不是单包 ECMP。

### 3.3 时间片抽样和负载缩放

抓包先按固定 input bin 聚合，但宽表只输出有 packet 的 bin。runner 随后按这些
非空 bin 的行序号，用 seed 选择互不重叠、固定行数的 segment；配置的 segment
长度必须是 input-bin 长度的整数倍。因此原抓包中的长空闲区不会按 wall-clock
原样保留。多个 segment 可以拼接成一条更长 trace，拼接后时间从零连续排列。

在 `source-destination` 模式下，同一批 segment 会用于所有 source ports，以保留
同一时间窗口内的完整 OD 关系。每个 packet 先映射 source/destination port，再累加
到对应的 `(source, time bin, destination)` 字节计数。source 与 destination 映射到
同一逻辑端口的字节仍会落在该 CSV 的对角列，后续 `RelativePortTrafficLoader` 加载时
忽略 self traffic，不进入交换机；这里不会尝试改选 prefix 候选集合中的另一个
destination port。

同一份已抽取 trace 会复用于全部目标负载。对每个 source trace，缩放器在每个
scale window 内计算除 self traffic 外的总字节数，并统一乘一个系数，使该 source
在该窗口趋近 `line rate × load percentage`。这种按 source、按窗口的统一缩放保留
窗口内部 destination 份额和微突发形状；整数取整以及原本没有流量的窗口可能造成
轻微偏差。它也意味着 load 参数描述每个 ingress 的 offered load，而不是只描述
整个交换机的一条总速率。

最终 trace 目录包含与逻辑端口数相同数量的 source CSV。每个 CSV 的第一列是
`time_us`，其余列是到所有绝对 destination ports 的字节预算；文件名显式编码 source
编号。`num-segments` 必须等于 port count，保证每个 source 都有一份输入。

当前 runner 采用 fixed-bin 快速抽样路径。虽然接口保留了 `min-total-bytes`，该路径
实际按连续非空行块抽样，并不使用这个阈值筛掉低流量 segment；不能把它当作有效的
采样下限。

### 3.4 从 trace bin 到仿真 UDP 流

仿真加载全部 source CSV，要求列数、destination 列名和端口数一致，且各文件内时间
单调。零字节与 self traffic 被忽略。默认非 aggregate 模式把每个非零
`(source, destination, time bin)` 变成一条有限大小 UDP 流：bin 时间给出基准起点，
字节数给出目标体量，应用以 source ingress line rate 发送。`aggregate` 模式则把
同一 source-destination 在所有 bin 的字节数合成一条流，会牺牲原始时间序列。

和 Traffic Matrix 一样，flow-start 模式可以在基准时间上增加 destination-oriented
偏移。默认 `random` 在同一 destination、同一 bin 的多源事件之间共享偏移；
`load-aware` 在保证流能够结束的边界内累积间隔；`load-aware-incast` 把一个
destination 的事件折叠到共同的安全起点；`zero` 完全保留 trace 基准时间。

仿真统一使用配置的 UDP payload 和 MTU，并按字节预算终止流。因此保留下来的是
PCAP 的 OD、时间箱和相对字节分布，而不是原始 TCP 状态、协议行为、逐包长度或原始
payload。仿真停止时间由最后一个 trace event、最大发送端排空时间和 drain guard
共同决定。

## 4. 配置项如何控制生成结果

Traffic Matrix 的关键配置可以分成四层：

| 配置层 | 主要选择 | 对 workload 的影响 |
| --- | --- | --- |
| 数据选择 | kind、epoch 数、随机 seed、显式 XML/清单 | 决定采用哪些 BRAIN OD 快照 |
| 时间组织 | epoch 时长、是否合并连续 epoch | 决定快照如何压缩到仿真时间以及是否先求和 |
| 空间与负载 | port count、port rate、load、`group_weighted` | 决定逻辑矩阵规模、总发送速率和组端口配额 |
| 映射与启动 | direct 变体（含 source-prefix 变体）/`buckets`、bucket 数、flow-start、ns-3 RNG | 决定组内 OD 如何落到端口以及有限流何时并发 |

`--prepare-only 1` validates the bundled matrices without running ns-3.
In XML mode it prepares a separate `traffic-matrix/` cache, leaving the
bundled matrices unchanged.

PCAP 的配置也分为四层：

| 配置层 | 主要选择 | 对 workload 的影响 |
| --- | --- | --- |
| 抓包解析 | PCAP、packet CSV、input-bin | 决定可用 packet、五元组和基础时间分辨率 |
| 端口映射 | traffic mode、端口数、`prefix-ecmp`、ECMP width、time slice | 决定 SIP 是否保留以及 prefix/flow 如何落到端口 |
| 抽样与整形 | segment 长度/数量、seed、scale window、load | 决定采用哪些非空时间段以及每个 source 的 offered load |
| 仿真重建 | payload、MTU、flow-start、aggregate、Topology YAML | 决定字节预算如何变成有限 UDP 流及其启动关系 |

原始 PCAP 到 packet CSV/宽表是独立的预处理步骤。backbone runner 的
`skip-generate` 默认用于复用已经生成的 per-source traces；需要重新抽样和缩放时，
才让 runner 进入 trace-generation 阶段。trace 生成一次后，同一份目录会被不同
目标 load 分别缩放成不同子目录；同一 load 的 trace 子目录再由不同容量配置和 BM
复用。

The MAWI runner defaults to the [bundled per-port traces](../../examples/hybrid-buffer/star-sim-backbone-tests/traces/)
with `prefix-ecmp`, eight candidate ports and a 400 µs time slice.
`--skip-generate 0` writes fresh samples to `<run-root>/generated-traces/`
unless an explicit `--trace-root` is supplied.

## 5. 两条 workload 应如何比较

Traffic Matrix 更适合控制宏观 OD 结构和目的端 oversubscription。BRAIN
`group_weighted` 特别强调机构前缀之间的流量守恒，并允许用不同逻辑端口数承载同一
组级结构。PCAP `prefix-ecmp` 更适合保留真实抓包的短时间波动和五元组多样性，再用
prefix 候选集合制造受控的 egress 聚集。

需要避免三种常见误读：

- The XML sampling interval describes the source data. The converter scales
  the offered load independently of the simulation epoch duration.
- sampled traffic matrix 在当前 backbone runner 中决定有限 UDP 流的总字节数，
  并不是按 epoch 原样切换发送速率。
- PCAP trace 不是 packet-accurate replay；`prefix-ecmp` 也不是仿真中的多跳 ECMP，
  而是离线完成的逻辑 egress 映射。

为了保证 BM 间可比性，应固定并保存：Traffic Matrix 的 XML 选择清单、group port
map、load、epoch 设置与 ns-3 RNG seed/run；PCAP 的 packet CSV、segment seed、
bin/segment/scale-window、port count、ECMP width、time-slice 和 load。runner 生成的
cache/reproducibility 配置、trace-generation log、`generated-traffic-flows.csv` 与
flow-monitor/trace 结果共同构成复现实验所需的证据链。

## 6. 实现索引

如果需要核对本章描述，可按以下顺序阅读：

- Traffic Matrix 编排：`run-star-sim-backbone-traffic-matrix.sh`
- SNDlib 与 `group_weighted` 转换：
  `examples/hybrid-buffer/tools/convert-sndlib-xml-to-backbone-matrix.py`
- 矩阵输入与 UDP workload：
  `examples/hybrid-buffer/applications/traffic-matrix-scenario.cc`、
  `traffic-matrix-app-helper.cc`、`helper/matrix-star-sim-helper.cc`
- PCAP 解析与端口映射：`examples/hybrid-buffer/tools/pcap_to_packet_csv.py`、
  `pcap_to_single_node_backbone.py`、`packet_csv_to_single_node_backbone.py`
- trace 抽样与缩放：`examples/hybrid-buffer/tools/batch_sample_single_node_backbone_segments.py`、
  `scale_single_node_backbone_csv.py`
- PCAP 编排与 UDP workload：`run-star-sim-backbone-pcap-trace.sh`、
  `examples/hybrid-buffer/tools/run_pcap_trace_pipeline.py`、
  `applications/relative-port-traffic-loader.cc`、
  `helper/relative-port-udp-star-sim-helper.cc`
- 星型场景入口：`examples/hybrid-buffer/star-sim-backbone-tests/`
