# STM32C5 NEKOLAB — Astra UI Lite 与串口终端

**STM32C5 NEKOLAB** 固件基于纯 C 轻量版 [oled-ui-astra-lite](https://github.com/AstraThreshold/oled-ui-astra-lite)（提交 `b3baa4b`），适配 240×135 ST7789V TFT，集成了硬件不可篡改 OTP 溯源 SN、示波器式 ADC 监测、PWM/RGB/蜂鸣器（含七阶三角钢琴彩蛋）、多路 UART 调试仪与外部 16 MiB SPI Flash 20×20 全量中文字库。

## 操作方式与 Astra UI Lite 交互特性

- **旋钮旋转（上拨 / 下拨）**：上下切换列表项（列表首尾循环）；进入参数编辑态时实时上下调值；在自定义页面（如 Display Test）内切换模式。
  - **滚轮加速度**：数值类参数（占空比、音量、亮度、自定义频率）支持速度自适应步进——一格一格慢拨时步进为 **1**（精确到 1% / 1 Hz），快速同向拨动自动加速（0–100 范围最高 ×10，频率范围最高 ×200），反向拨动立即回落至步进 1。
- **旋钮按下**：专门负责 **确定 / 进入**（按下即时响应）：进入子菜单、切换开关、触发按钮、进入/确认参数编辑、进入自定义页面（带沙漏幕布转场）。
- **USER 键（正面右下角）**：
  - **短按**：专门负责 **返回 / 取消**（松手触发）：取消参数编辑并静默回滚原值（不重播音效、不触发多余 Flash 写入）、退出自定义页面（带沙漏幕布转场）、返回上级菜单；在根目录短按退出至待机 2×2 仪表盘（`in_astra = false`）。
  - **长按（≥ 550 ms）**：任意深层子菜单或页面一键**直达首页根目录**（在根目录长按则直接进入待机仪表盘）。

移植还原并适配了以下 Astra UI Lite 标志性交互与视觉元素（按 240×135 屏幕比例缩放，基于帧间隔 `dt` 归一化保证约 60 FPS 丝滑动画）：

1. **顶部一级标题栏 + 层级/里程表页码**：根菜单显示粗体 **`STM32C5`**，子菜单左侧带 `<` 返回标识，右上角以机械里程表垂直滚字动画（`astra_roll_t`）实时显示页内位置（如 `2/4`），滑块编辑态切换为反色琥珀 **`EDIT`** 徽章；列表区域在分割线下方裁剪绘制，一屏显示 4 项大字菜单，超出时相机自动平滑滚屏。
2. **二阶弹簧「果冻光标」、色彩分层与棋盘格拖尾**：核心动效由二阶物理弹簧系统（[astra_anim.c](../third_party/astra_lite/astra_anim.c)）驱动，选中框上下边分别挂快/慢双弹簧（`SNAPPY` + `FOLLOW`），快速拨轮时自然拉伸回弹；滑块到限位时触发阻尼水平抖动（`WOBBLE`）；开关项采用 `31×15 px` 真半圆跑道胶囊，圆钮随二阶弹簧（`TOGGLE`）带速度拉伸滑行，且高亮条不覆盖右侧绿/灰独立色区。
3. **右侧平滑滚动条**：从分割线下方开始，带上下箭头端帽与居中防滑纹。
4. **顶部滑入信息栏（Info Bar）**：`astra_push_info_bar()`，带阴影、黑边遮罩、底边倒角线与动态宽度动画，用于开关切换、取消操作等轻量反馈。
5. **居中弹窗（Pop-Up）与模态双按钮确认框（Modal Dialog）**：除轻量提示弹窗外，新增 `astra_push_dialog()` 模态双按钮确认框（二阶弹性入场 + 按钮间弹簧反色滑块，用于 `系统信息` 恢复出厂设置二次确认与 `控件演示`），并为 `SPI Flash` 自检中状态增加旋转加载指示器（`astra_draw_spinner`）。
6. **行内胶囊开关、枚举循环与里程表滑块进度条**：开关项采用右侧独立色区的 `31×15 px` 真半圆跑道胶囊（ON 为实心青绿胶囊 + 右圆钮 + `|`；OFF 为空心冷灰描边 + 左圆钮 + `o`，拨动时圆钮带弹性滑动与速度拉伸）；滑块数值变化时带机械里程表垂直滚字动画；枚举类参数支持首尾循环；连续数值参数进入编辑态后在行底叠加 2 px 实时进度条，旋转实时生效到硬件，按下确认并落盘，按 USER 静默取消回滚。
7. **自定义页沙漏幕布转场、全局里程表滚动数字与 2×2 待机仪表盘**：进入/退出 `user_item` 时落下带像素沙漏与棋盘格下沿的全屏幕布；**全系统所有动态数字**（顶栏页码、滑块数值、列表动态徽章、`Standby View` 2×2 卡片的 ADC 电压/百分比、PWM 频率/占空比、RGB 亮度与逐秒进位运行时间，以及 ADC / UART 流量 / Input 计数 / System / Task Top 读数）均采用机械里程表从右到左错峰垂直滚字动画（`astra_roll_t`），变化期间自动升至 60 FPS，落定后回落低功耗休眠；`System Info` 恢复出厂设置采用带弹性双按钮滑块的模态确认弹窗。
8. **可选旋钮按键微音效（Key Sound）**：在 `Buzzer → Key Sound` 中可启停（支持掉电保存），旋钮步进、确定与返回提供轻脆短鸣反馈且不打断开机旋律或手动试听。

## 菜单结构

| 顶层入口 | 内容与外设测试功能 |
| --- | --- |
| **Peripherals** | 按单外设独立操作窗口组织：<br>• `ADC 示波 / ADC PA2`：示波器式大尺寸 64 点实时曲线表（16× 硬件过采样 + `VREFINT` 真基准校准，顶栏大字 `mV` 里程表读数 + 底栏 `min-max mV`），**旋转切换 `0-3.3V` 全量程 / `AUTO` 自动缩放，按下切换 `HOLD` 冻屏 / `LIVE` 实时**<br>• `PWM`：`PWM 开关`、`PWM 频率`（100 Hz – 50 kHz 真实 TIM12 调频）、`PWM 占空比`（0–100%，步进 1% + 加速度）<br>• `Buzzer`（已扁平化直达）：**`七阶钢琴 / Piano (Do-Si)`** 交互彩蛋页（7 枚纯白长键带二阶弹簧下压与 3D 前唇 + 5 枚实心短黑键按真钢琴 2+3 比例排布 + 红色琴档绒布 + 飘升 `♪` 音符，旋转滑奏、按下重击，退出自动保存）、`自定义频率`（200–8000 Hz 步进 1 Hz + 加速度）、`音量`、`开机音效`、`试听蜂鸣`、`按键音效`<br>• `RGB LED`：`RGB 颜色`（红/绿/蓝/关实时切换）、`RGB 亮度`（0–100%，步进 1% + 加速度）<br>• `SPI Flash`：外部 SPI2 NOR Flash（`PY25Q128HA` 16 MiB）型号、JEDEC ID、64 位 UID 与按下旋钮触发非阻塞 4 KiB 擦写校验 |
| **UART Ports** | `USART1`（PA9/PA10）、`USART2 DBG`（PA11/PA12 只读监看）、`UART4`（PA0/PA1）、`UART5`（PB13/PB12）。可调端口进入各自操作窗口：行内启停开关、上下拨轮调波特率（9600–921600）与帧格式（8N1/8E1/8O1/8N2）、一键试发 `STM32C5 UART test` 及实时流量统计页 |
| **TFT & Bench** | 纯屏幕检测与性能测试：`Color Pattern`（彩条与纯色自检）、`Display Test`（旋钮切换红/绿/蓝/白/黑、15 档灰阶与像素网格）、`Full FPS`（全屏 48 MHz SPI 刷新率测试）、`Interlaced`（奇偶行隔行场刷新测试） |
| **Widget Demo** | 集中体验 `Push Info Bar`、`Push Pop-Up`、`Demo Switch`、`Demo Slider`、`Input & Curtain` 与 `Confirm Dialog`（模态双按钮弹性确认弹窗） |
| **System** | 系统状态、硬件溯源与全局设置统一入口：<br>• `系统信息 / System Info`：旋钮翻页切换 `1/2 SYSTEM`（运行时间、串口错误、`NVM CFG`、SPI1 DMA，按下弹出模态双按钮确认恢复出厂设置）与 `2/2 TASK TOP`（各任务峰值耗时 µs + CPU% 进度条）<br>• `关于本机 / About`：不可篡改设备溯源页（`1/2 NEKOLAB` 显示 SN 码、批次/硬件版本、固件版本与硬件 OTP 锁态；旋转切换 `2/2 TRACE ID` 查看 96-bit 芯片硅片 UID、写号令牌与 64-bit 外置 Flash UID）<br>• `自动待机 / Auto Standby`（`Off / 30s / 60s / 120s`，掉电保存）<br>• `界面语言 / Language`（`中文` / `English` 实时切换并保留专业英文缩写，掉电保存） |
| **Standby View** | 退出至 2×2 待机仪表盘（ADC、PWM、RGB、系统运行时间全里程表滚动），任意操作立即唤醒返回菜单 |

## 串口终端

USART2 使用 115200、8N1，发送命令时以 CR、LF 或 CRLF 结尾。终端基于静态分配的 Embedded CLI（提交 `8e796cbf2263f055d43b6ad99b9ddc8feece4cfd`，[许可证](../third_party/embedded_cli/LICENSE.txt)），支持行编辑、历史和 Tab 补全。

| 命令 | 功能 |
| --- | --- |
| `help` | 查看命令列表 |
| `status` | 查看整机状态（含产品名、固件版本、SN、SPI1 DMA 与串口统计） |
| `id`、`id burn <SN> <HW> <BATCH> <YYYYMMDD> <TOKEN>` | 读取 96-bit 芯片 UID、64-bit Flash UID、OTP 锁态与 SN；产线一次性烧录并硬件永久锁定 STM32C542 OTP Block 0（`0x08FFE000` + `OTPBLR`），配套产线自动写号记账脚本 [provision_sn.py](../scripts/provision_sn.py) |
| `top`、`top reset` | 查看协作式调度器各任务运行次数、最近/最大耗时（µs）与 CPU 占用率，或清零统计 |
| `uart`、`uart 1` | 列出端口或查看指定端口的引脚与统计 |
| `uart 1 on`、`uart 1 baud 9600`、`uart 1 frame 8E1`、`uart 1 test` | 启停、调参和试发，与屏幕共享端口状态 |
| `adc read` | 采样 PA2 |
| `pwm on`、`pwm off`、`pwm duty 35` | 设置 PC15 的 1 kHz PWM 和占空比 |
| `log tail` | 查看最近 12 条事件，SRAM 中保留 32 条 |
| `beep`、`beep tone low`、`beep volume 35` | 播放、设置音调预设或相对音量 |
| `rgb`、`rgb brightness 35` | 切换板载 RGB 颜色或设置亮度 |
| `ui prev`、`ui next`、`ui enter`、`ui back` | 从终端远程导航屏幕 |
| `tft pattern` | 彩条与纯色自检 |
| `flash`、`flash test`、`flash upload` | 查看外部 SPI2 Flash 型号/JEDEC/UID、自检状态与外置中文字库状态（`CN Font`），启动非阻塞 4 KiB 擦写校验，或进入二进制字库烧录模式 |

串口中断将输入字节放入固定容量队列，主循环处理命令和输出。菜单和终端通过同一个设备操作接口更新状态和日志。运行日志保存在 SRAM，外置 16 MiB `PY25Q128HA`（SPI2 @ 18 MHz Fast Read `0x0B`）用于存储全量中文字库（地址 `0x000000–0x1347FF`，约 `1.20 MiB`，仅占 7.5% 容量），剩余 ~14.8 MiB 可自由扩展图标、图片或日志存储。

## 外置 Flash 全量中文字库与双语 UI

- **字库格式（`CNF1`）**：由 [flash_cn_font.py](../scripts/flash_cn_font.py) 从 `MapleMonoNormal-NF-CN-Medium.ttf` 离线光栅化全部 **20,992** 个 Unicode 常用汉字（`U+4E00..U+9FFF`），默认 20×20（19 px）1-bit MSB-first 位图（60 字节/字，兼容 16×16），总计 `1.20 MiB`，带 32 字节 CRC32 文件头，O(1) 直接寻址。
- **混合渲染与 64 槽 LRU 缓存**（[ext_font.c](../app/ext_font.c)、[astra_ui_draw_driver.c](../third_party/astra_lite/astra_ui_draw_driver.c)）：ASCII 字符继续由片内 `JetBrains Maple Mono` 渲染，UTF-8 汉字按需通过 SPI2 18 MHz 读取外置 Flash 并缓存在 64 槽 RAM LRU 缓存（约 4.3 KiB SRAM）中，命中后 0 SPI 开销，且完整支持 U8g2 裁剪窗与反色选择器 XOR 渲染。
- **串口烧录字库**（约 60–75 秒，CRC32 逐页校验）：

```sh
python3 scripts/flash_cn_font.py \
  --ttf ~/Library/Fonts/MapleMonoNormal-NF-CN-Medium.ttf \
  --port /dev/cu.usbmodemb7024c583
```

烧录完成后设备立即自动识别 `CNF1` 字库，无需重启即可呈现中文界面；在 `屏幕与设置 → 界面语言` 中可随时切换 `中文 / English` 并持久化到片内 Bank 2 Page 15。

## 掉电参数保存（片内 Flash）

在链接脚本中将 STM32C542 片内 Flash Bank 2 最后一页（Page 15，`0x0803E000–0x0803FFFF`，8 KiB）保留为参数存储区（见 [settings.c](../app/settings.c) 与 [stm32c542xc_flash.ld](../user_modifiable/Device/STM32C542CCU6/stm32c542xc_flash.ld)）：

- 保存内容：PWM 开关/频率/占空比、蜂鸣器音调/音阶/自定义频率/音量/开机音效预设、RGB 颜色/亮度，以及 USART1/UART4/UART5 的开关、波特率与帧格式。
- 磨损均衡与校验：每条记录 32 字节（2 个 128-bit 四字），带 Magic、版本号、递增序号与 CRC32；顺序追加写满 256 槽后再整页擦除，内容未变时跳过写入。
- 触发时机：菜单中确认保存或切换开关时立即发起非阻塞落盘；通过串口终端修改参数后约 2 秒自动落盘；固件烧录只擦除 Bank 1，重烧固件后已保存参数仍会保留。
- 非阻塞 RWW 状态机：利用 STM32C542 双 Bank Read-While-Write 特性，主程序运行在 Bank 1 时对 Bank 2 Page 15 的擦除和四字编程由 `settings_poll()` 非阻塞推进，不阻塞 UI 动画与串口响应。

## 裸机多任务架构与低功耗调度

- **协作式任务调度器 + DWT 性能剖析**（[scheduler.c](../app/scheduler.c)、[main.c](../main.c)）：主循环按任务表调度 `heartbeat`（500 ms）、`input`（5 ms）、`console`、`uart_dbg`、`device`、`display` 六个协作式任务，使用 Cortex-M33 `DWT->CYCCNT` 精确统计每个任务的执行次数、单次/峰值耗时（µs）与 CPU%，可通过串口 `top` / `top reset` 实时观测。
- **全链路消除阻塞热点**：
  - **SPI1 TX DMA + 双缓冲乒乓刷屏**（[tft_test.c](../tft_test.c)、[ui.c](../app/ui.c)）：使用 `LPDMA1_CH0` 异步搬运 8 行 RGB565 条带、`SPI1_IRQHandler`（`EOT`）通知传输完成；DMA 后台搬运条带 N 时 CPU 并行渲染条带 N+1。
  - **非阻塞 RGB / ADC / Flash**：WS2812/XL-1615 使用 DWT 计数满足 250 µs 帧间锁存，移除 `HAL_Delay(1)`；ADC1 采用 `StartConv` + `EOC` 非阻塞轮询；Bank 2 Flash 采用 RWW 非阻塞状态机。
- **事件队列与显示归属仲裁**：按键、编码器与串口 `ui` 命令统一通过 16 槽环形事件队列 `ui_post_event()` 投递；显示总线由 `disp_owner_t` 状态机在 UI 与彩条自检（Pattern）间显式仲裁。
- **零堆动态内存（Astra Lite 静态对象池）**：[astra_ui_item.c](../third_party/astra_lite/astra_ui_item.c) 使用编译期定长对象池彻底移除菜单树 `malloc()`，链接脚本将 `HEAP_SIZE` 收敛至 `0x400`。
- **硬件看门狗与 `__WFI()` 智能空闲休眠**：启用约 3 s 超时的 `IWDG`（通过 `DBGMCU` 在 SWD 调试暂停时自动冻结），所有任务无即时 CPU 工作时进入 `__WFI()`，由 SysTick、USART2、EXTI 或 SPI1/LPDMA1 中断零延迟唤醒。

## 渲染与主机端测试

- 绘图层使用 U8g2 240×135 1-bit 帧缓冲 + 8×4 前景色调网格，按最多 8 行条带做增量脏区比对，通过 48 MHz SPI1 + `LPDMA1_CH0` 双缓冲异步仅发送有变化的矩形区域（初始化及诊断使用 9 MHz）。接线与驱动细节见 [TFT 屏幕接线与驱动](TFT_屏幕接线与驱动.md)。
- 字体使用定制转换的 **JetBrains Maple Mono**（[ui_fonts.c](../app/ui_fonts.c)，由 [ttf_to_u8g2.py](../scripts/ttf_to_u8g2.py) 生成）：正文 `u8g2_font_jbm_17_tr`（17 px，1,486 B）与标题/大字数值 `u8g2_font_jbm_19b_tr`（19 px 粗体，1,623 B）。
- 主机端回归测试覆盖菜单导航、首尾循环、开关切换、滑块确认与取消回滚、Info Bar / Pop-Up 生命周期、沙漏幕布转场、相机滚屏、待机页退出/重入以及全屏/隔行帧率测试。在 `STM32C5_NEKOLAB/firmware` 目录运行：

```sh
cmake -S tests -B build/ui-host -G Ninja
cmake --build build/ui-host
ctest --test-dir build/ui-host --output-on-failure
```

## 构建与恢复

在 `STM32C5_NEKOLAB/firmware` 目录运行 `./build_c5.sh` 构建，加 `--flash` 同时烧录。

`build/board-backups/` 中保存了移植前的 256 KiB 片内 Flash 备份 `pre-astra-ui.bin`。需要恢复时，从工程目录执行：

```sh
arm-none-eabi-objcopy -I binary -O ihex --change-addresses 0x08000000 \
  build/board-backups/pre-astra-ui.bin build/board-backups/pre-astra-ui.hex
./flash_c5.sh build/board-backups/pre-astra-ui.hex
```
