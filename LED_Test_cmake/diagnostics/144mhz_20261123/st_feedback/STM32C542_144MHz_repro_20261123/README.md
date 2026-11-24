# STM32C542CCU6: 144 MHz HardFault and minimal-program counter inconsistency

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
