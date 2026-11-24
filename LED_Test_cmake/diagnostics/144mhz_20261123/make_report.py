"""从实机记录汇总结果，不访问或改写设备。"""
from pathlib import Path
import hashlib
import json
from bench import HERE, ROOT

rows = []
for path in sorted(HERE.glob('*/result.json')):
    data = json.loads(path.read_text())
    samples = [sample for run in data['runs'] for sample in run]
    name = data['name']
    faults = sum(bool(s['fault'][0] or s['fault'][1]) for s in samples)
    status = '短时未检出故障'
    if faults:
        status = '故障'
    elif name.startswith('minimal'):
        if any(s['diag'][1] != 4 for s in samples):
            status = '未进入测试阶段，作废'
        elif any(s['diag'][14] or not 0 <= s['diag'][2] - s['diag'][4] * 16 <= 16
                 for s in samples):
            status = '计数不一致'
    elif name.startswith('app_100'):
        bad = sum(((s['rcc'][7] >> 3) & 3) != 3 for s in samples)
        if bad:
            status = f'{bad} 次未达到目标时钟'
    if name == 'app_144_hse':
        status = '缺少 HSE 使能，作废，已重测'
    rows.append({'case': name, 'runs': len(data['runs']),
                 'seconds_per_run': data['duration'], 'status': status,
                 'fault_samples': faults})

(HERE / 'summary.json').write_text(json.dumps(rows, indent=2, ensure_ascii=False))
validation = json.loads((HERE / 'final_validation.json').read_text())
uart = (HERE / 'final_uart.log').read_text()
snapshots = validation['snapshots']
duration = snapshots[-1]['elapsed'] if snapshots else 0
assert duration >= 180, duration
assert all(s['fault'][0] == 0 and s['fault'][1] == 0 for s in snapshots)
assert all(s['flash_acr'] == 0x113 and ((s['rcc'][7] >> 3) & 3) == 3 for s in snapshots)
boots = json.loads((HERE / 'app_100_final/result.json').read_text())['runs']
assert len(boots) == 20
assert all(r[-1]['flash_acr'] == 0x113 and ((r[-1]['rcc'][7] >> 3) & 3) == 3
           and not r[-1]['fault'][0] and not r[-1]['fault'][1] for r in boots)
for label in ('Commands:', 'ADC PA2:', 'RGB: green', 'Buzzer: 4 kHz',
              'PWM PC15: 1 kHz, 50%', 'PWM PC15: off', 'TFT: color bars sent'):
    assert label in uart, label

elf = ROOT / 'build/debug_GCC_STM32C542CCU6/LED_Test.elf'
assert elf.read_bytes() == (HERE / 'app_100_final/firmware.elf').read_bytes()
digest = hashlib.sha256(elf.read_bytes()).hexdigest()
total_runs = sum(r['runs'] for r in rows if '作废' not in r['status'])
text = f'''# STM32C542CCU6 实机测试材料

日期：2026-11-23。详细解释见[实机复测报告](../../docs/144MHz_HardFault_复测报告.md)。

## 最终状态

- 默认工程：100 MHz、3 WS、WRHIGHFREQ=01，先完成时钟配置再开启 ICACHE。
- 最终固件 20/20 次 SWD 软件复位达到目标时钟配置，未检出 HardFault。
- 持续运行 {duration:.2f} s，{len(snapshots)} 个检查点的 CFSR/HFSR 均为零。
- 串口日志含 {uart.count('STM32C542CCU6 board test')} 次启动文本、{uart.count('ADC PA2:')} 条 ADC 回复、{uart.count('Flash JEDEC')} 条 Flash ID 回复。
- 串口日志起始可能含较早的 USB 缓冲数据；复位次数以 result.json 为准。连续字符压力操作未逐条收齐回复，不代表串口无丢包通过。
- Flash ID 实测 C8 60 18，与程序预期 C8 40 18 不符；未修改判断条件或 Flash 内容。
- 144 MHz 完整应用及完整 SRAM 应用未通过。下一步需要电源波形和换板/换芯片对照。
- 当前汇总含 {len(rows)} 项配置、{total_runs} 次有效记录。各次运行时长见下表；包含调试版及失败版，不能全部计为稳定性通过。

最终 ELF SHA-256：`{digest}`。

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
'''
for row in rows:
    text += f"| `{row['case']}` | {row['runs']} | {row['seconds_per_run']:g} | {row['status']} |\n"
text += '''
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
'''
(HERE / 'README.md').write_text(text)
print(f'{len(rows)} cases, {total_runs} runs, final soak {duration:.2f} s, SHA256 {digest}')
