# STM32C542CCU6 144 MHz HardFault 排查记录

- 日期：2026-11-23
- 芯片：STM32C542CCU6（256 KB Flash，64 KB SRAM）
- 板卡：自研板，TLV75533 3.3 V LDO 供电，24 MHz HSE 晶振
- 调试器：CMSIS-DAP（VID:PID `0xfaed:0x4874`，FW `V208 v0.1`）
- OpenOCD：`0.12.0+dev-00645-g49ef1d010`（ST 分支，2026-05-20）
- 工具链：`/opt/ST/STM32CubeCLT_1.21.0/GNU-tools-for-STM32`

---

## 1. 结论（2026-11-23 实机复测更新）

**当前可用方案是 100 MHz；144 MHz 的完整应用故障尚未解决，不能认定为内部 Flash 取指硬件缺陷。**

本次已重新编译、烧录并进行 Flash/SRAM、缓存、预取、等待周期和时钟源对照：

- 原工程把 WRHIGHFREQ 放在升频后设置，不符合 RM0522 的升频顺序；现已改为升频前同时设置 LATENCY/WRHIGHFREQ、回读确认并执行屏障。
- 修正顺序后，144 MHz 完整应用仍会 HardFault；关闭 ICACHE/预取、增加到 10 WS 也未解决。
- **完整应用的代码与向量表搬到 SRAM 后，144 MHz 仍失败；相同搬迁方式在 100 MHz 下可运行。** 因此不能把 SRAM 热循环的成功推广为完整应用的解决方案。
- 最小 Flash 程序在 144 MHz、关闭缓存时可以运行；开启 ICACHE 后发现计数一致性错误，即使 CFSR/HFSR 为零也不能判为通过。
- 因此故障范围已超出原文“只有 Flash 取指通路异常”的解释。供电瞬态、板级因素、芯片个体及其他配置因素仍需进一步区分。

默认工程保持 **100 MHz**，保留升频顺序修复，并将 ICACHE 启动移到时钟配置之后以规避重复启动失败。详细过程见[实机复测报告](144MHz_HardFault_复测报告.md)。复测数据与各版本固件见
[`diagnostics/144mhz_20261123`](../diagnostics/144mhz_20261123/)。
后面的早期实验记录需结合本节及新增复测报告解读。

---

## 2. 现象

把系统时钟切到 144 MHz 后，程序在初始化阶段进入 `HardFault_Handler`。
多次复位重跑，CFSR 值并不固定：

| CFSR | 含义 |
|---|---|
| `0x00000100` | BusFault：IBUSERR（指令总线错误） |
| `0x00020000` | UsageFault：INVSTATE（非法执行状态） |
| `0x01000000` | UsageFault：UNALIGNED（非对齐访问） |
| `0x00008200` | BusFault：PRECISERR + BFARVALID（访问非法地址） |

HFSR 始终为 `0x40000000`（FORCED），即由上述故障升级而来。

### 两个已解析的故障现场

1. PC 落在 `HAL_CORTEX_NVIC_SetPriority`
   （`stm32c5xx_drivers/hal/stm32c5xx_hal_cortex.c:386`）。
2. PC 落在 `HAL_GPIO_Init`
   （`stm32c5xx_drivers/hal/stm32c5xx_hal_gpio.c:379`）。
   这个现场更典型：异常栈里的 R0/R1/R2 都是正常 GPIOA 地址，
   但 **R7（栈帧指针）已被破坏成 `0x00020000`**，
   随后执行 `ldr r3, [r7, #56]` 访问 `0x00020038`，触发 BusFault。

这种「寄存器/指令被随机破坏、故障地址每次不同」的表现，
是典型的取指或执行流被破坏，而不是某条固定逻辑错误。

---

## 3. 时钟配置本身的核对结果

故障时读回的 RCC/FLASH 寄存器，证明时钟配置是正确的。

### 3.1 PSI：HSI/18 = 8 MHz 参考 → 144 MHz

| 寄存器 | 值 | 解码 |
|---|---|---|
| `RCC_CR1` @ `0x44020C00` | `0x00001133` | HSIS 就绪、PSIS 使能且就绪 |
| `RCC_CR2` @ `0x44020C04` | `0x10120000` | PSIFREQ=144 MHz，PSIREF=8 MHz，PSIREFSRC=HSI/18 |
| `RCC_CFGR1` @ `0x44020C1C` | `0x0000001B` | SW=PSIS，SWS=PSIS（已切换成功） |
| `FLASH_ACR` @ `0x40022000` | `0x00000125` | LATENCY=5 WS，WRHIGHFREQ=10b，PRFTEN=1 |

也就是说：参考源、倍频目标、系统时钟切换、Flash 等待周期全部符合预期，
CPU 仍然崩。

### 3.2 换参考源也无效

| 配置 | 关键寄存器 | 结果 |
|---|---|---|
| HSI/18 8 MHz → PSI 144 | `CR2=0x10120000` | HardFault |
| HSE 24 MHz → PSI 144 | `CR2=0x10300000`，`CR1=0x00031122`（HSEON/HSERDY 均置位） | HardFault |
| HSIS 直连 144（不走 PSI） | `CR1=0x00000033`，`CFGR1=0x00000009` | HardFault |

三种 144 MHz 时钟路径均出现失败，其中 HSI/18 参考 PSI 与 HSIS 直连共用 HSI，不能称为完全独立的源。结果表明故障并非只发生在 PSI 路径。
同时也说明 **板上 24 MHz 晶振工作正常**（HSE 能稳定起振）。

---

## 4. Flash 相关配置逐项排除

RM0522 Table 20 的官方要求：

| HCLK 频率 | LATENCY | WRHIGHFREQ |
|---|---|---|
| 0–34 MHz | 0 WS | 00 |
| 34–68 MHz | 1 WS | 00 |
| 68–102 MHz | 2 WS | 01 |
| 102–136 MHz | 3 WS | 01 |
| **136–144 MHz** | **4 WS** | **10** |

排查结果：

- 4 WS、5 WS、10 WS 都试过，**全部 HardFault**；
- WRHIGHFREQ 设为 10b（136–170 MHz 档），仍然失败；
- 实测 `FLASH_ACR` 确实是写入的值（例如 10 WS 时读到 `0x12A`）；
- ICACHE 关闭：失败；
- 预取 `PRFTEN` 关闭：失败；
- ICACHE + 预取同时关闭：失败；
- MPU 完全关闭（使用默认内存映射）：失败。

结论：**不是等待周期不够，也不是缓存/预取/MPU 配置问题。**

---

## 5. 关键对照实验一：代码在 SRAM 中执行 144 MHz

把「切时钟 + 热循环」整段代码放进 SRAM（`.data` 段，启动时由 Flash 拷贝），
切换到 144 MHz 后完全不从 Flash 取指。

结果：

```
PC     = 0x20000124      (SRAM 热循环内)
xPSR   = 0x69000000      (Thread)
CFSR   = 0x00000000
HFSR   = 0x00000000
CFGR1  = 0x0000001B      (SYSCLK = PSIS)
ACR    = 0x00000025      (5 WS + WRHIGHFREQ=10b)
```

连续运行数秒无任何故障，LED 正常翻转。

**该结果仅说明这段 SRAM 热循环在当时的短时测试中未出现故障，不能排除其他负载下的核心、总线或供电问题。后续完整应用的 SRAM 版本在 144 MHz 仍失败。**

---

## 6. 关键对照实验二：144 MHz 下从 Flash 读数据

在 SRAM 代码里以 144 MHz 反复读取内部 Flash。
为避免被 Flash 的 128-bit 读缓冲「作弊」，每次跨越 16 条不同的 128-bit 行
（地址 `0x08000000 + i * 0x800`，i = 0..15）取样比较。

结果：

```
diag_flash_reads  = 0x000AE788   (714,632 次)
diag_flash_errors = 0x00000000   (0 次错误)
CFSR              = 0x00000000
CFGR1             = 0x0000001B   (144 MHz)
```

**该结果说明所选地址和读取模式在该次测试中没有检测到数据错误，不能证明全部 Flash 数据访问模式都可靠。**

---

## 7. 关键对照实验三：ICACHE 命中监控

打开 ICACHE 的 hit/miss 监视器后，在 144 MHz 下运行并读回：

```
ICACHE_CR    = 0x00030005   (EN=1, 2-way, HITMEN=1, MISSMEN=1)
ICACHE_SR    = 0x00000002   (BSYENDF=1, BUSYF=0，失效已完成)
ICACHE_HMONR = 0x029178AB   (命中 43,153,579 次)
ICACHE_MMONR = 0x00000084   (缺失 132 次)
```

ICACHE 确实在缓存 Flash 取指，但系统依然 HardFault。

命中/缺失计数只能证明 ICACHE 参与了访问，不能据此确定错误发生在命中路径、旁路路径或其他硬件中。
后续复测发现：144 MHz 最小程序启用 ICACHE 后出现计数一致性错误；完整应用即使从 SRAM 执行、关闭 ICACHE 仍然失败。
**原先将根因直接归结为 C-Bus/ICACHE 硬件的推断已撤回。**

---

## 8. 当前工程配置（已烧录验证）

为了先让板子可用，系统时钟已改为 **100 MHz**。

修改文件：[`generated/hal/mx_rcc.c`](../generated/hal/mx_rcc.c)

| 项目 | 值 |
|---|---|
| HSI | 144 MHz |
| PSI 参考 | HSI/18 = 8 MHz |
| PSI 输出 | **100 MHz** |
| SYSCLK | PSIS = 100 MHz |
| HCLK/APB1/APB2/APB3 | 100 MHz，全部不分频 |
| Flash LATENCY | **3 WS**（Table 20 要求 2 WS，留 1 级余量） |
| WRHIGHFREQ | **01**（68–136 MHz 档） |

对应代码位置：

- `mx_rcc.c:61` → `config_psi.psi_out = HAL_RCC_PSI_OUT_100MHZ;`
- `mx_rcc.c` → 升频前设置 `HAL_FLASH_ITF_LATENCY_3` 并回读确认。
- `mx_rcc.c` → 升频前设置 `HAL_FLASH_ITF_PROGRAM_DELAY_1` 并回读确认。

`mx_system.c` 中 MPU、NVIC 正常初始化；ICACHE 改为在系统和外设时钟配置之后初始化并启动，运行时未关闭缓存。该调整在本次重复复位测试中规避了 PSI 初始化错误。

### 实测结果

连续运行 5–6 秒后 halt：

```
PC    = main() 主循环内（或 HAL_UART_Receive / UART 等待函数）
xPSR  = 0x09000000   (Thread)
CFSR  = 0x00000000
HFSR  = 0x00000000
CR1   = 0x00005133
CR2   = 0x00120000   (PSIFREQ=100 MHz, PSIREF=8 MHz, PSIREFSRC=HSI/18)
CFGR1 = 0x0000001B   (SYSCLK = PSIS)
ACR   = 0x00000113   (3 WS, WRHIGHFREQ=01, PRFTEN=1)
GPIOC_ODR bit13 在翻转（LED 心跳）
```

USART2 串口、按键、蜂鸣器、RGB、ADC 等主循环功能正常运行。

---

## 9. 芯片身份核对

| 项目 | 值 |
|---|---|
| `DBGMCU_IDCODE` | `0x1001644F` |
| DEV_ID（IDCODE & 0xFFF） | `0x44F` |
| REV_ID | `0x1001` |
| FLASH size / package | `0x00100100` → 256 KB / package code 0x0010 |
| UID | `0x00700043` `0x3135510B` `0x38353833` |

读出的 Flash 容量与 STM32C542CC 规格（256 KB）一致，器件 ID 正常，
不像是被改标的其他型号。

---

## 10. 硬件检查

依据原理图（SCH_Schematic3）与数据手册：

| 项目 | 原理图 | 手册要求 | 结论 |
|---|---|---|---|
| VDD | TLV75533 3.3 V LDO | 2.7–3.6 V | 满足 |
| VCAP | 2.2 µF | 2.2 µF | 满足 |
| 去耦 | 4.7 µF + 多颗 100 nF | 常规要求 | 满足 |
| HSE | 24 MHz 晶振 | 支持 | 实测 HSEON/HSERDY 置位，起振正常 |
| SWD | PA13/PA14 | 支持 | 读写正常 |

以上仅为原理图及静态参数核对。未测量 MCU 引脚附近 VDD/VCAP 的升频瞬态、纹波和负载响应，尚不能排除板级电源或焊接因素。

---

## 11. 文档与社区依据

### 参考手册 RM0522

- **Table 20**：136–144 MHz 推荐 4 WS + WRHIGHFREQ=10b。
- **FLASH 读取**：Flash 使用 AHB 接口时钟 HCLK，无独立 Flash 时钟源。
- **FLASH 读取时序流程**：先改 LATENCY/WRHIGHFREQ 并回读确认，再切换时钟源/分频。
- **ICACHE 7.4.5**：ICACHE 关闭时为「同周期直通」；启用前应等待失效过程结束
  （BUSYF=0 / BSYENDF=1）。本工程实测 ICACHE 已正确使能且就绪。
- **第 129 页注意事项**：默认 AHB 区域可缓存，禁止缓存的区域需用 MPU 关闭，
  否则可能 HardFault。

### 勘误表 ES0676（Rev 2，2026-07）

共 16 页，列出的限制项包括 Core、LSE、ADC、COMP、RNG、LPTIM、RTC、I2C、
USART、LPUART、SPI、FDCAN 等，
**没有任何关于 Flash / PSI / HSI 144 MHz / 取指 的条目**。

### ST 社区同症状帖子

- [STM32C552 HSI 144MHz clock](https://community.st.com/t5/stm32cubemx2-mcus/stm32c552-hsi-144mhz-clock/td-p/899890)

帖子描述：使用 STM32C552，HSIS 或 PSIS 切 144 MHz 都会进 `HardFault_Handler`；
用 HSIDIV3，或在 AHB 上做 /2 分频，就正常。
回复中有社区用户建议核对等待周期，作者确认生成代码已配置 4 WS。可见的 ST 技术版主回复要求提供 `.ioc2` 文件，未给出已验证的解决方案。

这与本板实测现象完全一致。

---

## 12. 如何复现 144 MHz 失败

把 [`generated/hal/mx_rcc.c`](../generated/hal/mx_rcc.c) 改为：

```c
config_psi.psi_out = HAL_RCC_PSI_OUT_144MHZ;
...
HAL_FLASH_ITF_SetLatency(HAL_FLASH, HAL_FLASH_ITF_LATENCY_5);
...
HAL_FLASH_ITF_SetProgrammingDelay(HAL_FLASH, HAL_FLASH_ITF_PROGRAM_DELAY_2);
```

重新编译、烧录后，上电数毫秒内即进入 `HardFault_Handler`。

编译：

```bash
/Applications/CLion.app/Contents/bin/cmake/mac/aarch64/bin/cmake \
  --build /Users/reach/Project/Clion_Project/STM32C5_Project/LED_Test_cmake/build/debug_GCC_STM32C542CCU6 \
  --parallel 4
```

烧录：

```bash
/Users/reach/Project/Clion_Project/OpenOCD/OpenOCD/install/bin/openocd \
  -s /Users/reach/Project/Clion_Project/OpenOCD/OpenOCD/install/share/openocd/scripts \
  -f /Users/reach/Project/Clion_Project/STM32C5_Project/LED_Test_cmake/openocd.cfg \
  -c 'tcl_port disabled' -c 'gdb_port disabled' \
  -c 'program {/Users/reach/Project/Clion_Project/STM32C5_Project/LED_Test_cmake/build/debug_GCC_STM32C542CCU6/LED_Test.elf} verify reset exit'
```

运行并检查：

```bash
/Users/reach/Project/Clion_Project/OpenOCD/OpenOCD/install/bin/openocd \
  -s /Users/reach/Project/Clion_Project/OpenOCD/OpenOCD/install/share/openocd/scripts \
  -f /Users/reach/Project/Clion_Project/STM32C5_Project/LED_Test_cmake/openocd.cfg \
  -c 'tcl_port disabled' -c 'gdb_port disabled' \
  -c 'init' -c 'reset run' -c 'sleep 300' -c 'halt' \
  -c 'reg pc' -c 'mdw 0xE000ED28 2' \
  -c 'mdw 0x44020C00 2' -c 'mdw 0x44020C1C 1' -c 'mdw 0x40022000 1' \
  -c 'shutdown'
```

---

## 13. 后续可选方案

### 方案 A：保持 100 MHz（当前状态，推荐先这样做）

- 本次重复复位及 180 s 运行未检出故障，尚不代表长期可靠性验证；
- 只改了一处时钟配置，风险最低；
- 如果应用对 100 MHz 够用，这是最省事的选择。

### 方案 B：代码搬到 SRAM，运行在 144 MHz（复测未通过）

- 早期仅验证过 SRAM 热循环；这不足以证明完整应用可用。
- 本次已将完整应用代码及向量表搬迁到 SRAM，并测试关闭缓存/预取、同时搬迁只读数据的版本，144 MHz 仍会故障。
- 相同搬迁方式在 100 MHz 下可运行，因此当前不把 SRAM 搬迁列为已验证的解决办法。
- 测试固件与独立链接脚本保留在诊断目录中，不修改默认启动代码和链接脚本。

### 方案 C：换芯片 / 批次，或联系 ST 支持

- 本记录中的寄存器快照和对照实验可以直接作为复现材料；
- 建议同时询问是否有未公开的 C-Bus/ICACHE 144 MHz 限制或新硅片修订。

---

## 14. 附录：本次使用过的关键地址

| 外设/寄存器 | 地址 |
|---|---|
| RCC_CR1 | `0x44020C00` |
| RCC_CR2 | `0x44020C04` |
| RCC_CFGR1 | `0x44020C1C` |
| RCC_CFGR2 | `0x44020C20` |
| FLASH_ACR | `0x40022000` |
| ICACHE_CR | `0x40030400` |
| ICACHE_SR | `0x40030404` |
| ICACHE_HMONR | `0x40030410` |
| ICACHE_MMONR | `0x40030414` |
| DBGMCU_IDCODE | `0x44024000` |
| UID / FLASHSIZE | `0x08FFF800` / `0x08FFF80C` |
| SCB_CFSR / HFSR | `0xE000ED28` / `0xE000ED2C` |
| MPU_CTRL | `0xE000ED94` |

