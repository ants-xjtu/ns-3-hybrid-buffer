# gem5 HBM2 时序参数表

模型：`HBM_2000_4H_1x64`（`HBM2Stack` 默认使用）。内存时钟 **1000 MHz**，`tCK = 1 ns`，数据率 **2000 Mb/s/pin**，BL4。默认 stack：4 GiB、8 个物理 channel、16 个 64-bit pseudo-channel。

| 参数（源码名称） | 周期数（CK） | 时间 |
|---|---:|---:|
| `tCK` | 1 | 1 ns |
| `tRCD`（读） | 12 | 12 ns |
| `tRCD_WR`（写） | 6 | 6 ns |
| `tRP` | 14 | 14 ns |
| `tRAS` | 28 | 28 ns |
| `tCL`（读延迟） | 18 | 18 ns |
| `tCWL`（写延迟） | 7 | 7 ns |
| `tBURST` | 2 | 2 ns |
| `tCCD_L` | 3 | 3 ns |
| `tWR` | 14 | 14 ns |
| `tRTP` | 5 | 5 ns |
| `tWTR` | 4 | 4 ns |
| `tWTR_L` | 9 | 9 ns |
| `tRTW` | 18 | 18 ns |
| `tRRD` | 4 | 4 ns |
| `tRRD_L` | 6 | 6 ns |
| `tXAW`（激活窗口，窗口内最多 4 次激活） | 16 | 16 ns |
| `tRFC` | 220 | 220 ns |
| `tREFI` | 3900 | 3900 ns（3.9 μs） |
| `tAAD` | 1 | 1 ns |
| `tCS` | 0 | 0 ns |
| `tXP` | 8 | 8 ns |
| `tXS` | 216 | 216 ns |

注：本表完整列出该模型类中显式赋值的时间参数，按源码赋值保留；CK 列由时间除以 1 ns 得到。它们是 **gem5 模型配置，不是 AU50 实测值或厂商保证值**；`tRTW/tWTR` 的计时语义以 gem5 控制器实现为准。未显式赋值的继承参数不在本表中，不能据此认为其不存在。

来源：[gem5 stable 分支 hbm.py](https://github.com/gem5/gem5/blob/stable/src/python/gem5/components/memory/dram_interfaces/hbm.py)（本次对话已核对源码）；[HBM2 参数讨论 #1578](https://github.com/orgs/gem5/discussions/1578)。`stable` 为可变分支，复现实验应另行固定所用 commit。
