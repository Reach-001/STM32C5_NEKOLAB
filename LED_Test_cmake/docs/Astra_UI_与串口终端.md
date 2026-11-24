# STM32C542 Astra UI 与串口终端

上电进入板载首页。首页一屏显示 4 个入口，波轮转到边缘时整排横向滑动，屏幕两端出现箭头提示还有被移出屏幕的入口：UART 进入串口调试，Periph 进入 ADC、PWM、蜂鸣器和 RGB，System 查看主频、运行时间、终端错误和外部 Flash 状态，Tests 进入测试区，Theme 切换整套配色，Scope 显示 ADC 滚动波形，Timer 是秒表。使用旋钮移动选中项，短按进入或确认，长按返回。首页只在屏幕下方显示当前选中项的名称。正面右下角的 USER 键也可以返回，子页底栏右侧标出 `USER: Back`。

首页的磁贴、角框选框和滑动都由本工程自绘：Astra 的磁贴渲染会把负坐标传给 U8g2（无符号坐标），滑出屏幕的图标会回绕成花屏，所以首页没有使用 Astra 的 Tile 渲染。

从 System、Tests、Theme、Scope、Timer 退回首页时，选框先保持列表行的窄框，落地后连续长成磁贴大小的角框，与 UART、Periph 退出时 Astra 选框的回弹一致。自绘页里的列表（如 Test Lab 各层菜单）使用时间基缓动，选中框平滑滑到新的一行。

旋钮两相由 EXTI8（PA8）和 EXTI14（PB14）采集。相对上一版反转方向，菜单到首尾时停止。连续转动时按 50 ms 间隔逐项移动，反向转动会清除尚未显示的反方向积压。

## 蜂鸣器和 RGB

Periph → Buzzer 提供 Low、Mid、High 三种频率预设（2.6、4.0、5.4 kHz），Volume 用 0–100% 设置相对驱动档位，Play 试听。音量档位映射到 TIM2 PWM 占空比，0% 静音，音量的实际听感取决于蜂鸣器的频响。默认 Mid、60%。

Periph → RGB LED 提供颜色轮换和 0–100% 亮度调节。默认 10%，保存时立即更新板载 RGB 灯。两项设置均保存在 RAM。

## UART 调试页

| 端口 | TX | RX | 用途 |
| --- | --- | --- | --- |
| USART1 | PA9 | PA10 | 可启停和调参 |
| USART2 | PA11 | PA12 | 调试终端，详情仅供监看 |
| UART4 | PA0 | PA1 | 可启停和调参 |
| UART5 | PB13 | PB12 | 可启停和调参 |

从端口列表选中串口后短按进入详情。Enabled 在第一项。Baud 和 Format 支持旋钮切换候选值，短按应用。Traffic 显示 RX/TX 字节数、最后一个 RX 字节和接收错误数，短按可试发 `STM32C5 UART test`。USART2 保持终端参数 115200 8N1。

屏幕右上角显示每秒写完且具有内容变化的 UI 帧数。仅 FPS 数字变化的刷新不计入，静止页面会降到 0 FPS。

进入、返回和保存后回到上一级均使用约 190 ms 的横向页面过渡。过渡只移动内容区，页眉和按键提示留在原位。

## 串口

USART2 使用 115200、8N1，发送命令时以 CR、LF 或 CRLF 结尾。终端支持行编辑、历史和 Tab 补全。

| 命令 | 功能 |
| --- | --- |
| `help` | 查看命令列表 |
| `status` | 查看整机状态 |
| `uart`、`uart 1` | 列出端口或查看指定端口的引脚与统计 |
| `uart 1 on`、`uart 1 baud 9600`、`uart 1 frame 8E1`、`uart 1 test` | 启停、调参和试发，与屏幕使用同一端口状态 |
| `adc read` | 采样 PA2 |
| `pwm on`、`pwm off`、`pwm duty 35` | 设置 PC15 的 1 kHz PWM 和占空比 |
| `log tail` | 查看最近 12 条事件，SRAM 中保留 32 条 |
| `beep`、`beep tone low`、`beep volume 35` | 播放、设置音调预设或相对音量 |
| `rgb`、`rgb brightness 35` | 切换板载 RGB 颜色或设置亮度 |
| `ui prev`、`ui next`、`ui enter`、`ui back` | 从终端导航屏幕 |
| `tft pattern`、`tft probe`、`tft pins` | 原有彩条、整块显存和引脚诊断 |
| `flash` | 显示待换件状态 |

串口中断将输入字节放入固定容量队列，主循环处理命令和输出。菜单和终端通过同一个设备操作接口更新状态和日志。外部 SPI Flash 处于待换件状态，日志保存在 SRAM。

## 首页新增入口

| 入口 | 功能 |
| --- | --- |
| Theme | 四套配色（Ice、Mint、Amber、Rose）实时切换，同时改变首页磁贴配色与页眉颜色 |
| Scope | 25 Hz 采样 PA2 的 ADC 读数，画成 60 点的滚动波形，短按立即补采一次 |
| Timer | 秒表，精确到毫秒，短按开始/暂停，返回键退出 |

## Test Lab

首页把波轮转到 System 后面的 Tests，短按直接进入。USER 返回上一级，菜单会记住各层的选中项。Test Lab 每层菜单的选中框按时间基缓动，会平滑滑到新的一行，而不是瞬间跳转。

- **Display → Solid colors** 可看红、绿、蓝、白、黑。**Gray steps** 显示 15 档灰阶。**Pixel grid** 可观察像素边界和网格连续性。
- **Input** 计数下一项、上一项和短按，进入页面时重新计数。
- **Widgets → Basic controls** 可试开关与滑杆。滑杆范围 0–100%，短按复位到 50%。**Confirm dialog** 可选取消或确认，再进入结果页。这里的开关和滑杆使用测试值，适合验证控件交互。
- **Toggles → Check list** 四项勾选清单，旋转移动焦点、短按切换。**Option row** 用旋钮按 10% 调值并显示刻度，短按复位到 50%。**Radio set** 三选一，旋转移动焦点，短按选中。
- **Animated → Progress** 进度条自动从 0 走到 100 循环，短按或旋转暂停/继续。**Stepper** 每按一次 +5，满 100 后再按回到 0。**Bars** 相位错开的声波条形图，用来观察像素连续性和帧刷新，同样支持暂停。

System 页和 Test Lab 的进入、返回同样使用约 190 ms 的横向滑动，页眉和按键提示固定，只有内容区随过渡移动。

在 LED_Test_cmake 目录运行以下命令，可在开发机上回归页面导航、选中框缓动和显示缓冲。

```sh
cmake -S tests -B build/ui-host -G Ninja
cmake --build build/ui-host
ctest --test-dir build/ui-host --output-on-failure
```

## 绘图与来源

正文、菜单和按键提示用 8×13 等宽字体，页眉用 9×15 粗体。首页固定显示四个入口，UART 设置、串口统计和外设详情用两列显示标签与数值。[8×13 字体](https://github.com/olikraus/u8g2/blob/master/tools/font/build/single_font_files/u8g2_font_8x13_mr.c) · [9×15 粗体](https://github.com/olikraus/u8g2/blob/master/tools/font/build/single_font_files/u8g2_font_9x15B_mr.c)

移植使用完整 Astra UI 上游进行比对，包含上游的磁贴、列表、选择器、相机及控件。C5 平台层用 U8g2 做 240×135 的 1-bit 绘图，完成的画面按 4 行条带与已发送内容比较，每轮只发送一个有变化的矩形，可以跳过同一条带内相隔较远的静态区域。旋钮输入可在条带交界处替换尚未发完的画面。动画按 20 ms 调度，完整页面的传输时间仍受 SPI 带宽限制。ST7789 保留实测通过的复位时序。UI 使用 14.4 MHz SPI1，像素数据按四字节打包进 FIFO，初始化及诊断使用 9 MHz。像素缓冲保留 1-bit，每个 8×4 区域另存一个前景色索引。蓝色用于状态，绿色用于控制，琥珀色用于事件及待处理提示。

- Astra UI 使用提交 `88716a62f84c41838458fd159841fe67e6a86f87`。许可证保存为 GPL-3.0。C5 移植调整了配置共享、页面坐标初始化、帧缓冲长度及无 RTTI 构建。[上游源码](https://github.com/AstraThreshold/oled-ui-astra/tree/88716a62f84c41838458fd159841fe67e6a86f87) · [许可证](../third_party/astra/LICENSE)
- Embedded CLI 使用提交 `8e796cbf2263f055d43b6ad99b9ddc8feece4cfd`，采用静态分配。[上游源码](https://github.com/funbiscuit/embedded-cli/tree/8e796cbf2263f055d43b6ad99b9ddc8feece4cfd) · [许可证](../third_party/embedded_cli/LICENSE.txt)

## 构建与恢复

在 LED_Test_cmake 目录运行 `./build_c5.sh` 构建。需要烧录时可运行 `./build_c5.sh --flash`。

本机的 `build/board-backups/pre-astra-ui.bin` 是移植前的 256 KiB 片内 Flash 备份。需要恢复时，从工程目录执行：

```sh
arm-none-eabi-objcopy -I binary -O ihex --change-addresses 0x08000000 \
  build/board-backups/pre-astra-ui.bin build/board-backups/pre-astra-ui.hex
./flash_c5.sh build/board-backups/pre-astra-ui.hex
```
