# STM32C542 Astra UI 与串口终端

上电进入板载首页。UART 进入串口调试，Periph 进入 ADC、PWM、蜂鸣器和 RGB，System 查看主频、运行时间、终端错误和外部 Flash 状态，Tests 进入测试区。Tests 后面有三个 Demo 入口，每个入口有五个演示项，供检查首页横向滚动和列表滚动。使用旋钮移动选中项，短按进入或确认，长按返回。正面右下角的 USER 键也可以返回，子页底栏右侧标出 `USER: Back`。

首页的 FPS 入口连续切换两种接近的灰色，持续刷新整个屏幕并显示实际完成的帧率。其后的 Fields 入口交替更新偶数行和奇数行，每一场只发送其中一半左右的像素，显示每秒完成的场数和折算出的完整画面数。屏幕有 135 行，因此两场分别发送 68 行和 67 行；每行需单独设置地址窗口，命令开销不减半。短按 USER 或长按旋钮返回。这两个页面不使用普通动画的 20 ms 刷新间隔，用于测量刷新吞吐量；测试结果不代表面板扫描频率，也不等同于局部刷新的帧率。

各入口的页眉和菜单选中框沿用首页主题色：UART 为蓝色、Periph 为绿色、System 为琥珀色、Tests 为玫红色。状态提示和显示测试图案保留各自的颜色。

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

## Test Lab

首页把波轮转到 System 后面的 Tests，短按直接进入。USER 返回上一级，菜单会记住各层的选中项。Test Lab 每层菜单的选中框按时间基缓动，会平滑滑到新的一行，而不是瞬间跳转。

- **Display → Solid colors** 可看红、绿、蓝、白、黑。**Gray steps** 显示 15 档灰阶。**Pixel grid** 可观察像素边界和网格连续性。
- **Input** 计数下一项、上一项和短按，进入页面时重新计数。
- **Widgets → Basic controls** 可试开关与滑杆。滑杆范围 0–100%，短按复位到 50%。**Confirm dialog** 可选取消或确认，再进入结果页。这里的开关和滑杆使用测试值，适合验证控件交互。
- **Toggle Test → Check list** 提供 UART、ADC、PWM、RGB 四项独立开关，旋转移动焦点、短按切换。**Option row** 用旋钮按 10% 调值并显示刻度，短按复位到 50%。**Radio set** 三选一，旋转移动焦点，短按选中。

System 页和 Test Lab 的进入、返回同样使用约 190 ms 的横向滑动，页眉和按键提示固定，只有内容区随过渡移动。Test Lab 的菜单选中框按时间基缓动；返回首页时选择框从列表位置移动到对应图标。

在 LED_Test_cmake 目录运行以下命令，可在开发机上回归页面导航、选中框缓动和显示缓冲。

```sh
cmake -S tests -B build/ui-host -G Ninja
cmake --build build/ui-host
ctest --test-dir build/ui-host --output-on-failure
```

## 绘图与来源

正文、菜单和按键提示用 8×13 等宽字体，页眉用 9×15 粗体。首页一次显示四个入口，旋钮移动到边缘后横向滚动。UART 设置、串口统计和外设详情用两列显示标签与数值。[8×13 字体](https://github.com/olikraus/u8g2/blob/master/tools/font/build/single_font_files/u8g2_font_8x13_mr.c) · [9×15 粗体](https://github.com/olikraus/u8g2/blob/master/tools/font/build/single_font_files/u8g2_font_9x15B_mr.c)

移植使用完整 Astra UI 上游进行比对，包含上游的磁贴、列表、选择器、相机及控件。C5 平台层用 U8g2 做 240×135 的 1-bit 绘图，完成的画面按最多 8 行条带与已发送内容比较，每轮只发送一个有变化的矩形，可以跳过同一条带内相隔较远的静态区域。旋钮移动时先发送完当前帧，再绘制最新选中位置，减少同一画面混入多个动画帧。动画按 20 ms 调度，完整页面的传输时间仍受 SPI 带宽限制。ST7789 保留实测通过的复位时序。UI 暂用 48 MHz SPI1 试验（144 MHz PSI 经 1.5 分频，再由 SPI 二分频），像素数据按四字节打包进 FIFO，初始化及诊断使用 9 MHz。像素缓冲保留 1-bit，每个 8×4 区域另存一个前景色索引。

按板载面板对应的 [Wisevision 规格书](https://www.jx-wisevision.com/uploads/SPEC-N114-2413THBIG01-H13.pdf)，接口为四线 SPI，图纸标注 ST7789V。参考 [ST7789V 规格书](https://dl.espressif.com/dl/schematics/ST7789V_SPEC_V1.0.pdf) 第 7.4.3 节，写时钟周期至少 66 ns（约 15.15 MHz）；当前 48 MHz 试验配置超过该规格。14.4 MHz 是当前 144 MHz PSI 和 SPI 分频组合中不超过该上限的最高频率，仍需确认实际信号时序。

2026-11-24 板端 FPS 页面短时对照：14.4 MHz、4 行条带及原像素转换约 20 FPS；8 行条带、优化像素转换及 UI 编译优化后约 21–22 FPS。14.4 MHz 下传输 240×135 RGB565 的纯数据理论上限约 27.8 FPS；屏幕接收正确性和信号波形尚未通过回读或示波器确认。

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
