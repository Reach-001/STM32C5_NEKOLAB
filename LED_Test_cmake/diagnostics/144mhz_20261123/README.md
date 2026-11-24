# STM32C542CCU6 实机测试材料

日期：2026-11-23。详细解释见[实机复测报告](../../docs/144MHz_HardFault_复测报告.md)。

## 最终状态

- 默认工程：100 MHz、3 WS、WRHIGHFREQ=01，先完成时钟配置再开启 ICACHE。
- 最终固件 20/20 次 SWD 软件复位达到目标时钟配置，未检出 HardFault。
- 持续运行 180.03 s，7 个检查点的 CFSR/HFSR 均为零。
- 串口日志含 28 次启动文本、1 条 ADC 回复、30 条 Flash ID 回复。
- 串口日志起始可能含较早的 USB 缓冲数据；复位次数以 result.json 为准。连续字符压力操作未逐条收齐回复，不代表串口无丢包通过。
- Flash ID 实测 C8 60 18，与程序预期 C8 40 18 不符；未修改判断条件或 Flash 内容。
- 144 MHz 完整应用及完整 SRAM 应用未通过。下一步需要电源波形和换板/换芯片对照。
- 当前汇总含 39 项配置、178 次有效记录。各次运行时长见下表；包含调试版及失败版，不能全部计为稳定性通过。

最终 ELF SHA-256：`ef0dc2520cf4bfa932d3156207a247eaacaa53aeede19e607506aa91cb605070`。

## 记录索引

- `original/`：测试前源文件、ELF、MAP、256 KB 应用 Flash 完整备份及现场快照。
- 每个测试目录：`firmware.elf`、`result.json`、`openocd_commands.json`；独立构建的版本另有源文件、MAP 和构建参数。
- `startup_breakpoint_commands.json`：原始 100 MHz 初始化失败的硬件断点取证。
- `before_startup_fix/`、`after_20ms_wait/`：未奏效版本及中止的持续测试记录。
- `final_validation.json`、`final_uart.log`：最终版本的持续运行与串口记录。
- `final_restore.json`：补充 144 MHz 测试后恢复 100 MHz 的现场与串口回复。
- `openocd.log`：OpenOCD 日志；每次设置日志输出会覆盖该文件，逐项 Tcl 命令/回复以各目录 JSON 为准。

## 全部配置

| 配置目录 | 次数 | 每次运行 s | 结果 |
|---|---:|---:|---|
| `app_100_cache_after_clock` | 20 | 0.3 | 短时未检出故障 |
| `app_100_corrected` | 20 | 1 | 6 次未达到目标时钟 |
| `app_100_final` | 20 | 1 | 短时未检出故障 |
| `app_100_no_cache_startup` | 20 | 0.3 | 短时未检出故障 |
| `app_100_startup_trace` | 15 | 0.5 | 短时未检出故障 |
| `app_144_cache_after_clock` | 2 | 3 | 故障 |
| `app_144_corrected` | 3 | 2 | 故障 |
| `app_144_extended_ready_wait` | 1 | 2 | 故障 |
| `app_144_hse` | 2 | 2 | 缺少 HSE 使能，作废，已重测 |
| `app_144_hse_enabled` | 2 | 3 | 故障 |
| `app_144_hsi` | 2 | 2 | 故障 |
| `app_144_masked_switch` | 2 | 2 | 故障 |
| `app_144_no_cache` | 3 | 3 | 故障 |
| `app_144_no_cache_no_prefetch` | 3 | 3 | 故障 |
| `app_144_no_prefetch` | 3 | 3 | 故障 |
| `app_144_ws10` | 3 | 3 | 故障 |
| `app_sram_100` | 2 | 5 | 短时未检出故障 |
| `app_sram_144` | 3 | 5 | 故障 |
| `app_sram_144_all_rodata` | 2 | 5 | 故障 |
| `app_sram_144_no_cache` | 2 | 5 | 故障 |
| `app_sram_144_no_cache_no_prefetch` | 2 | 5 | 故障 |
| `minimal_100_psi_ready_time` | 15 | 0.1 | 短时未检出故障 |
| `minimal_flash_100` | 2 | 3 | 短时未检出故障 |
| `minimal_flash_100_both_verify` | 2 | 4 | 短时未检出故障 |
| `minimal_flash_144` | 3 | 3 | 短时未检出故障 |
| `minimal_flash_144_both_verify` | 2 | 4 | 计数不一致 |
| `minimal_flash_144_cache` | 2 | 3 | 计数不一致 |
| `minimal_flash_144_cache_only_verify` | 2 | 4 | 计数不一致 |
| `minimal_flash_144_div2` | 2 | 10 | 短时未检出故障 |
| `minimal_flash_144_prefetch_only_verify` | 2 | 4 | 短时未检出故障 |
| `minimal_flash_144_systick` | 2 | 4 | 短时未检出故障 |
| `minimal_flash_144_verify` | 2 | 4 | 短时未检出故障 |
| `minimal_flash_144_ws10` | 2 | 3 | 短时未检出故障 |
| `minimal_flash_hse144` | 2 | 3 | 未进入测试阶段，作废 |
| `minimal_flash_hse144_corrected` | 2 | 4 | 短时未检出故障 |
| `minimal_flash_hsi144` | 2 | 3 | 短时未检出故障 |
| `minimal_flash_switch_144` | 2 | 4 | 短时未检出故障 |
| `minimal_sram_144` | 2 | 30 | 短时未检出故障 |
| `minimal_sram_144_systick` | 2 | 4 | 短时未检出故障 |

## 复现

测试需连接原板及 CMSIS-DAP。启动 OpenOCD，使用工程 `openocd.cfg`，开启 Tcl 6666 和 GDB 3333。
`bench.py` 会擦写所选 ELF 覆盖的应用 Flash 页，不修改选项字节。先保存当前固件，再运行所需单项：

```bash
python3 diagnostics/144mhz_20261123/bench.py replay_case /absolute/path/to/firmware.elf --duration 3 --repeats 3
```

最小程序的诊断数组地址为 `0x2000e000`，单项复现时加入 `--diag-address 0x2000e000`。
`minimal.c`/`minimal.ld` 与 `run_minimal.py` 用于构建新对照；历史测试应使用各目录保存的源代码快照。
`build_app_variant.py` 复用工程的编译参数生成独立应用 ELF；基准系统初始化取自 `original/`，时钟代码取自 `app_144_corrected/`，传入源文件可覆盖。

`verify_final.py` 会烧录当前默认构建，测试 20 次复位、串口命令和 180 s 持续运行。串口需关闭其他监视器。
完成后运行 `make_report.py` 重新汇总记录。实机结果仅适用于这块板、本次负载和测试时长，不能代替温度、断电上电及长期可靠性验证。
