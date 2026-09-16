# AU50 XCU50 HBM2 时序参数

HBM 时钟：800 MHz；tCK：1.25 ns；数据率：1600 Mb/s/pin；AXI / DFI 时钟：400 MHz。

| 参数 | 配置原值 | 周期数（CK） | 换算时间 |
| --- | ---: | ---: | ---: |
| tRC | 0x26 | 38 | 47.50 ns |
| tRAS | 0x1B | 27 | 33.75 ns |
| tRCDRD | 0x0C | 12 | 15.00 ns |
| tRCDWR | 0x08 | 8 | 10.00 ns |
| tRP | 0x0C | 12 | 15.00 ns |
| tRRDS | 0x04 | 4 | 5.00 ns |
| tRRDL | 0x04 | 4 | 5.00 ns |
| tFAW | 0x0D | 13 | 16.25 ns |
| tRTP | 0x05 | 5 | 6.25 ns |
| tWTRS | 0x03 | 3 | 3.75 ns |
| tWTRL | 0x07 | 7 | 8.75 ns |
| tXP | 0x06 | 6 | 7.50 ns |
| tRFC | 0x0D0 | 208 | 260.00 ns |
| tRFCSB | 0x80 | 128 | 160.00 ns |
| tRREFD | 0x07 | 7 | 8.75 ns |
| tREFI | 0x0C30 | 3120 | 3.90 μs |
| WL | 0x07 | 7 | 8.75 ns |
| RL | 0x16 | 22 | 27.50 ns |
| tWR_0 至 tWR_1 | 0x0D | 13 | 16.25 ns |
| tWR_2 至 tWR_15 | 0x0F | 15 | 18.75 ns |

注：沿用上述 Vivado 2025.1 XCU50 HBM IP revision 17 配置解析结果，按 1 CK = 1.25 ns 换算；仅适用于该 IP 实例。
