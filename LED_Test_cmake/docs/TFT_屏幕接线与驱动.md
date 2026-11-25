# 板载 1.14 英寸 TFT 接线与驱动

STM32C542CCU6 核心板上焊接 1.14 英寸、135 × 240 像素的 13 针 TFT，立创料号 C2890618，面板对应 Wisevision N114-2413THBIG01-H13，控制器为 ST7789V，接口为四线 SPI。[立创物料页](https://item.szlcsc.com/3115566.html) · [面板规格书](https://www.jx-wisevision.com/uploads/SPEC-N114-2413THBIG01-H13.pdf) · [ST7789V 规格书](https://dl.espressif.com/dl/schematics/ST7789V_SPEC_V1.0.pdf)

## 原理图与接线

![图 1　13 针屏接口、CS 下拉和独立背光电路](assets/tft/tft-panel-schematic.png)

![图 2　STM32C542CCU6 屏幕相关引脚](assets/tft/stm32-tft-pinout.png)

| 信号 | STM32 端 | 屏端 U3 | 配置 |
| --- | --- | --- | --- |
| SDA / MOSI | PA4（U1-14） | 3 | SPI1，AF4 |
| SCL | PA5（U1-15） | 4 | SPI1，AF5 |
| DC / RS | PA6（U1-16） | 5 | 推挽输出，低为命令，高为参数或像素 |
| RESET | PA3（U1-13） | 6 | 推挽输出，低有效 |
| CS | R15（10 kΩ）下拉 | 7 | 常低，固定选中 |
| GND | 板上地 | 8、13 | — |
| VDD | 3.3 V | 10 | 控制器供电，规格 2.4–3.3 V |

背光由 LEDA、LEDK 和 Q1 独立控制（第 11、12 脚）。FPC 没有引出 SDO，无法回读控制器 ID 或状态。

## 驱动要点

驱动位于 [tft_test.c](../tft_test.c)，以非阻塞状态机完成复位、初始化和刷屏。

- **复位期间 SCK 保持高电平**：RESET 拉低到释放后的等待期间，PA5 切为 GPIO 输出高电平；发送 `0x11`（Sleep Out）前再拉低并交还 SPI1。若复位期间 SCK 为低，屏幕不显示。正常传输仍为 SPI Mode 0。[PA5 复位电平控制](../tft_test.c#L281)
- **时序**：RESET 低电平 100 ms，释放后约 200 ms 发送 `0x11`，再等待 120 ms 发送其余配置。
- **显示窗口**：横屏，列 40–279、行 53–187。RGB565 高字节先发，一帧 64,800 字节。
- **SPI 速率**：初始化和诊断使用 9 MHz（PCLK2 144 MHz / 16）；UI 刷屏切换到 48 MHz（144 MHz PSI 经 PSIK 1.5 分频得 96 MHz，再由 SPI 二分频），像素数据按四字节打包写入 FIFO。48 MHz 高于 ST7789V 规格书 §7.4.3 给出的写时钟上限（周期 66 ns，约 15 MHz），但本板实测显示正常。

## 诊断命令

串口终端中保留以下屏幕诊断命令：

| 命令 | 功能 |
| --- | --- |
| `tft pattern` | 重新初始化并显示彩条及红、绿、蓝、白、黑纯色 |
| `tft probe` | 以 5 种 MADCTL 方向写满整块 240×320 显存，用于排除窗口偏移问题 |
| `tft pins` | RST、DC、SCLK、MOSI 依次输出 1 Hz 方波，可用万用表在 FPC 焊盘上逐脚确认通断 |
