from pathlib import Path
import hashlib, html, json, shutil, subprocess, zipfile

ROOT=Path(__file__).resolve().parents[3]
DIAG=ROOT/'diagnostics/144mhz_20261123'
OUT=Path(__file__).resolve().parent
PACKAGE=OUT/'STM32C542_144MHz_repro_20261123'
PACKAGE.mkdir(exist_ok=True)
SDK=Path('/opt/ST/STM32CubeCLT_1.21.0/GNU-tools-for-STM32/bin')
for source, target in [(ROOT/'arch/cmsis/CMSIS/Core/Include',PACKAGE/'include/cmsis')]:
    shutil.copytree(source,target,dirs_exist_ok=True)
(PACKAGE/'include/device').mkdir(parents=True,exist_ok=True)
for filename in ['stm32c5xx.h','stm32c542xx.h','system_stm32c5xx.h']:
    shutil.copy2(ROOT/'stm32c5xx_dfp/Include'/filename,PACKAGE/'include/device'/filename)
(PACKAGE/'licenses').mkdir(exist_ok=True)
shutil.copy2(ROOT/'arch/cmsis/LICENSE.md',PACKAGE/'licenses/CMSIS_LICENSE.md')
shutil.copy2(ROOT/'stm32c5xx_dfp/LICENSE.md',PACKAGE/'licenses/STM32_DFP_LICENSE.md')

cases={
 'minimal_flash_144_both_verify':{'VERIFY_COUNTERS':1,'ICACHE_ENABLED':1,'PREFETCH_ENABLED':1},
 'minimal_flash_144_cache_only_verify':{'VERIFY_COUNTERS':1,'ICACHE_ENABLED':1},
 'minimal_flash_100_both_verify':{'CLOCK_MHZ':100,'FLASH_WS':3,'VERIFY_COUNTERS':1,'ICACHE_ENABLED':1,'PREFETCH_ENABLED':1},
 'minimal_flash_144_verify':{'VERIFY_COUNTERS':1},
 'minimal_sram_144_systick':{'RUN_FROM_RAM':1,'VERIFY_COUNTERS':1,'ENABLE_SYSTICK':1},
}
redact=lambda t:t.replace(str(ROOT),'${PROJECT}').replace('/Users/reach/','${USER_HOME}/')
verified=[]
for name,defines in cases.items():
    dest=PACKAGE/'cases'/name
    dest.mkdir(parents=True,exist_ok=True)
    for filename in ['minimal.c','minimal.ld','firmware.elf','result.json','openocd_commands.json']:
        src=DIAG/name/filename
        if filename.endswith('.json'):
            (dest/filename).write_text(redact(src.read_text()))
        else:shutil.copy2(src,dest/filename)
    (dest/'defines.json').write_text(json.dumps(defines,indent=2))
    subprocess.run([str(SDK/'arm-none-eabi-objcopy'),'-O','binary',str(dest/'firmware.elf'),str(dest/'firmware.bin')],check=True)

for name in ['app_144_corrected','app_144_no_cache_no_prefetch','app_144_hse_enabled','app_144_hsi','app_sram_144','app_sram_144_no_cache_no_prefetch','app_100_final','app_100_corrected','app_100_cache_after_clock','app_144_cache_after_clock']:
    dest=PACKAGE/'application_evidence'/name
    dest.mkdir(parents=True,exist_ok=True)
    for filename in ['result.json','openocd_commands.json','mx_rcc.c','mx_system.c']:
        src=DIAG/name/filename
        if src.exists():(dest/filename).write_text(redact(src.read_text()))
for filename in ['final_validation.json','startup_breakpoint_commands.json','summary.json']:
    (PACKAGE/filename).write_text(redact((DIAG/filename).read_text()))

rebuild='''from pathlib import Path
import argparse, json, subprocess
ROOT=Path(__file__).resolve().parent
p=argparse.ArgumentParser()
p.add_argument('--toolchain-bin',type=Path,default=Path(''))
a=p.parse_args()
compiler=str(a.toolchain_bin/'arm-none-eabi-gcc') if str(a.toolchain_bin)!='.' else 'arm-none-eabi-gcc'
objcopy=str(a.toolchain_bin/'arm-none-eabi-objcopy') if str(a.toolchain_bin)!='.' else 'arm-none-eabi-objcopy'
for case in sorted((ROOT/'cases').iterdir()):
 defs=json.loads((case/'defines.json').read_text())
 args=[compiler,'-mcpu=cortex-m33','-mthumb','-mfloat-abi=soft','-O0','-g3','-ffreestanding','-fno-builtin','-nostdlib','-Wall','-Wextra','-Werror','-DSTM32C542xx','-I'+str(ROOT/'include/cmsis'),'-I'+str(ROOT/'include/device'),'-T'+str(case/'minimal.ld'),'-Wl,-Map='+str(case/'rebuilt.map'),*['-D'+k+'='+str(v) for k,v in defs.items()],str(case/'minimal.c'),'-o',str(case/'rebuilt.elf')]
 subprocess.run(args,check=True)
 subprocess.run([objcopy,'-O','binary',str(case/'rebuilt.elf'),str(case/'rebuilt.bin')],check=True)
 match=(case/'firmware.bin').read_bytes()==(case/'rebuilt.bin').read_bytes()
 print(case.name,'matches recorded firmware binary:',match)
 if not match:raise SystemExit('Binary mismatch: toolchain version or source differs')
'''
(PACKAGE/'rebuild.py').write_text(rebuild)
result=subprocess.run(['python3',str(PACKAGE/'rebuild.py'),'--toolchain-bin',str(SDK)],check=True,capture_output=True,text=True)
(PACKAGE/'rebuild_validation.txt').write_text(redact(result.stdout))
print(result.stdout)
for path in PACKAGE.rglob('rebuilt.*'):
    path.unlink()

report='''# STM32C542CCU6: 144 MHz HardFault and minimal-program counter inconsistency

Date: 2026-11-23. Request: please help reproduce and identify whether this is a configuration, board, individual-device, toolchain/debug, or silicon limitation. No claim of a confirmed silicon defect or series-wide issue is made.

## Hardware and software

- Device: STM32C542CCU6, 256 KB Flash, 64 KB SRAM, custom board.
- Supply: TLV75533 3.3 V LDO; documented VCAP capacitor 2.2 uF; external HSE crystal 24 MHz.
- Previously recorded raw DBGMCU_IDCODE: 0x1001644F. DEV_ID using the device-header mask 0xFFF is 0x44F; raw REV_ID is 0x1001. Please confirm its mapping to the marketed silicon revision.
- STM32C5 CMSIS device headers and HAL package: 2.1.0. The minimal example does not link HAL or the application.
- Compiler: GNU Tools for STM32 14.3.rel1.20251027-0700, arm-none-eabi-gcc 14.3.1 20250623; -O0, Cortex-M33, Thumb, soft float for minimal examples.
- CMSIS-DAP v2 probe, firmware V208 v0.1, SWD 100 kHz. ST OpenOCD 0.12.0+dev-00645-g49ef1d010, 2026-05-20.
- Frequency is inferred from RCC configuration/status; no independent oscilloscope/MCO frequency measurement has been made.
- Tests used SWD software reset, not automated power cycling. VDD/VCAP transient/ripple measurements and a second board/chip comparison are still outstanding.

## Primary standalone reproduction

The `cases` directory includes exact source snapshots, linker scripts, original tested ELF/BIN files, defines, and raw halted-state snapshots. CMSIS/device headers and licenses are supplied. A portable rebuild has been checked with the original compiler: all five rebuilt binary images match the tested .bin images byte for byte.

1. Build using `python3 rebuild.py --toolchain-bin /path/to/GNU-tools-for-STM32/bin`, or use a supplied firmware image.
2. Program a case's `firmware.bin` into application Flash at 0x08000000 (or use the corresponding ELF). This overwrites application Flash; do not change option bytes.
3. Reset and run for at least 4 seconds, then halt. Read 24 32-bit words from 0x2000E000, SCB_CFSR (0xE000ED28), HFSR (0xE000ED2C), RCC and FLASH_ACR.
4. Compare `minimal_flash_144_both_verify` with `minimal_flash_100_both_verify`, and with `minimal_flash_144_verify` (ICACHE disabled).

The primary minimal firmware uses HSI/18=8 MHz as PSI reference, PSIS as SYSCLK, AHB/APBs /1. Flash parameters are set and read back before switching. At 144 MHz: 4 WS and WRHIGHFREQ=2 (ACR 0x124 with prefetch). At 100 MHz: 3 WS and WRHIGHFREQ=1 (ACR 0x113). Clock setup runs in SRAM and waits 100000 iterations after switching before entering the Flash loop. IRQs are disabled in the primary cases. The code does not use a heap, libc, UART, DMA, external memory, or HAL. It only configures PC13 as an output in addition to core/clock/Flash/cache controls.

The loop compares 16 Flash data samples with low-speed reference readings held in SRAM, increments a read counter once per sample, and a loop counter once per complete batch. A separate function in SRAM checks `reads == loops * 16` after each complete batch.

Diagnostic words:
- [0] signature 0xC5422026; [1] stage (4 = test loop reached).
- [2] read count; [3] Flash sample mismatch count; [4] completed loop count; [5] simple arithmetic mismatch count.
- [6..11] captured CFSR, HFSR, BFAR, stacked PC, stacked LR, stacked xPSR if HardFault occurs.
- [12] Flash ACR readback before clock switch; [13] RCC_CFGR1 after switch.
- [14] batch-counter mismatch count; [15] expected reads at last mismatch; [16] actual reads at last mismatch; [17] SysTick count in the optional SysTick test.

At a halt in the middle of a normal batch, reads may be 0..16 ahead of loops*16. Word [14] is checked inside SRAM only after a full batch, avoiding this sampling ambiguity.

Observed 144 MHz + ICACHE + prefetch, first run at approximately 4 s:
- RCC_CR1=0x00001133, RCC_CR2=0x10120000, RCC_CFGR1=0x0000001B, FLASH_ACR=0x00000124, ICACHE_CR=0x5.
- stage=4, reads=80781, loops=735250, mismatch_count=735245.
- Last saved expected reads=11764000, actual reads=80768.
- Flash sample mismatch count=0, CFSR=0, HFSR=0.
- The second run also has counter inconsistencies. At 144 MHz with ICACHE on but prefetch off, both tested runs also report inconsistencies.

At 100 MHz + ICACHE + prefetch, both 4 s control runs have mismatch_count=0. At 144 MHz with ICACHE disabled, the corresponding short control runs have mismatch_count=0. These are observations on one board, not evidence proving where corruption occurs.

## Full-application observations (supporting evidence)

The full application enters HardFault at 144 MHz after clock switch, including with corrected Flash parameter ordering, 10 WS, ICACHE/prefetch disabled, or alternate HSIS / HSE-referenced PSI clock paths. CFSR varies, e.g. 0x00008200 (PRECISERR + BFARVALID), 0x00000100 (IBUSERR), 0x00100000 (STKOF), or 0x01000000 (UNALIGNED); HFSR is typically 0x40000000.

Relocating the full application's code and vector table to SRAM also fails at 144 MHz, including variants with ICACHE disabled and rodata moved. The corresponding SRAM relocation at 100 MHz runs in short controls. Consequently this cannot currently be isolated to Flash instruction fetch, and the simple SRAM-loop pass is not presented as a full application solution.

An additional 100 MHz startup issue was seen when ICACHE was enabled before RCC setup: 6/20 resets returned an initialization error before switching clocks. A hardware breakpoint caught HAL_RCC_PSIS_Enable returning HAL_ERROR; its driver uses a 2 ms readiness timeout. Adding a bounded extra 20 ms wait did not eliminate the issue. Deferring ICACHE initialization/start until after clock setup produced 20/20 successful short resets, followed by the final firmware's 20/20 resets and 180.03 s runtime without detected faults at seven checkpoints. This is a board-specific workaround observation, not a diagnosis of the underlying cause. The same ordering at 144 MHz still faults.

## Questions for ST

1. Can you reproduce the supplied minimal counter inconsistency at 144 MHz on a known-good STM32C542 board, with the same compiler or an independent toolchain?
2. Are there any mandatory PSI / internal regulator / Flash / ICACHE / SRAM / MPU or clock-transition requirements missing from this example?
3. Are there applicable known issues beyond the publicly listed ES0676 Rev 2 entries, or a recommended package/silicon revision or workaround?
4. Could you advise the next electrical measurements, and whether an individual-device/sample analysis is appropriate?
5. Please provide a support reference/case number and route this to the STM32C5 technical team if needed.

A similar symptom is reported for STM32C552 at https://community.st.com/stm32cubemx2-mcus-151/stm32c552-hsi-144mhz-clock-165881 ; the device differs and no common root cause has been established.

Complete private application sources, schematic excerpts and further logs can be provided if required. This initial package intentionally contains the standalone reproduction and selected application evidence, rather than a complete application Flash backup or unique device UID.
'''
(PACKAGE/'README.md').write_text(report)
manifest={str(p.relative_to(PACKAGE)):hashlib.sha256(p.read_bytes()).hexdigest() for p in PACKAGE.rglob('*') if p.is_file()}
(PACKAGE/'SHA256.json').write_text(json.dumps(manifest,indent=2))
zip_path=OUT/'STM32C542_144MHz_repro_20261123.zip'
with zipfile.ZipFile(zip_path,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
    for f in sorted(PACKAGE.rglob('*')):
        if f.is_file():z.write(f,str(f.relative_to(OUT)))
with zipfile.ZipFile(zip_path) as z:
    assert z.testzip() is None
print('ZIP',zip_path,'BYTES',zip_path.stat().st_size,'FILES',len(manifest)+1)
subject='STM32C542CCU6：144 MHz HardFault 与最小程序计数异常，请协助复现（100 MHz 对照通过）'
body='''<p>ST 中国 MCU 技术支持团队，您好：</p>
<p>我们在一块使用 <b>STM32C542CCU6</b> 的自研板上遇到 144 MHz 运行异常，已做多组实机对照。希望请 STM32C5 技术团队协助复现并定位，确认是否存在配置遗漏、板级/芯片个体因素或已知限制。<b>目前尚未确定根因，也不将其表述为系列通病或已确认的芯片缺陷。</b></p>
<p><b>关键现象：</b></p><ol>
<li>完整应用在 144 MHz 下进入 HardFault；修正 Flash 参数升频顺序、调整等待周期至 10 WS、关闭缓存/预取、替换时钟来源均未解决。代码及向量表搬到 SRAM 的完整应用也会失败，因此目前不能归因于 Flash 取指通路。</li>
<li>更适合复现的独立最小程序不依赖 HAL、libc、DMA 或外部存储：144 MHz 开启 ICACHE 时，虽然 CFSR/HFSR 都为零，读计数与循环计数出现明显不一致；RAM 中的检查函数也记录了错误。约 4 秒时，完成循环 735250 次，理论至少完成 11764000 次读取，但记录读取计数仅 80781。100 MHz 开启缓存的对照、以及 144 MHz 关闭缓存的短时对照未检出该计数错误。</li>
<li>默认工程目前采用 100 MHz，并把 ICACHE 启动移到时钟配置之后。最终版本连续 20 次软件复位、180.03 秒运行及 7 个故障检查点均未检出故障。这个顺序调整尚不能解决 144 MHz 问题。</li>
</ol>
<p><b>环境：</b>STM32C542CCU6（256 KB Flash / 64 KB SRAM），TLV75533 3.3 V LDO，自研板，24 MHz HSE。主要复现使用 HSI/18=8 MHz 作为 PSI 参考，PSIS 144 MHz，AHB/APB 不分频；升频前设置并回读 4 WS + WRHIGHFREQ=2。CMSIS/Device 与 HAL 包 2.1.0，GCC 14.3.1（GNU Tools for STM32 14.3.rel1），CMSIS-DAP v2，ST OpenOCD 0.12.0+dev-00645-g49ef1d010。此前记录的 DBGMCU_IDCODE 原始值为 0x1001644F（DEV_ID 按 0xFFF 掩码为 0x44F，REV_ID 原始值 0x1001），请协助确认对应硅片修订。</p>
<p><b>附件：</b>独立最小复现源码、设备/CMSIS 头文件及许可、5 组已实测 ELF/BIN、原始寄存器与计数快照、应用关键对照记录，以及英文说明。附件中的可移植重建脚本已验证：使用原工具链重建的 5 组二进制均与实测二进制逐字节一致。</p>
<p><b>希望协助：</b></p><ol>
<li>能否在已知正常的 STM32C542 开发板上复现该最小程序？</li>
<li>是否遗漏了 PSI、内部稳压器、Flash、ICACHE、SRAM、MPU 或时钟切换的必要配置？是否有 ES0676 Rev 2 之外适用的已知问题、推荐软件/硅片版本或规避方法？</li>
<li>建议下一步做哪些供电/时序测量？是否需要进行芯片样品分析？请提供支持编号或协助转交 STM32C5 技术团队。</li>
</ol>
<p><b>尚未验证：</b>目前只有这一块板，尚未进行另一块板/芯片对照；未用示波器测量 VDD/VCAP 瞬态，也未独立测量 MCO 时钟、做温度及自动断电上电测试。上述频率依据 RCC 配置/状态判定，尚不能排除板级因素。</p>
<p>参考社区中一个 STM32C552 的类似现象（型号不同，不能认定根因相同）：<a href="https://community.st.com/stm32cubemx2-mcus-151/stm32c552-hsi-144mhz-clock-165881">STM32C552 HSI 144MHz clock</a>。完整私有应用、相关原理图片段及更多记录可按需要进一步提供。</p>
<p>感谢协助，请直接回复本邮件。</p>'''
(OUT/'email.html').write_text(body)
(OUT/'email_subject.txt').write_text(subject+'\n')
(OUT/'send_request.json').write_text(json.dumps({'to':'mcu.china@st.com','subject':subject,'attachment_files':[str(zip_path)],'payload':{'mime_type':'text/html','charset':'UTF-8','body':{'content':body}},'response_fields':['id','thread_id','label_ids','snippet']},ensure_ascii=False,indent=2))
