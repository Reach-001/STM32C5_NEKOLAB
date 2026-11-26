# STM32C5_Project

基于 STM32C542CCU6 核心板的板级验证工程：144 MHz 主频，板载 1.14 英寸 ST7789V TFT 运行纯 C 移植的 Astra UI Lite（含滑入信息栏、弹窗、行内开关/滑块与沙漏幕布转场），配合旋钮、USART2 串口终端和板载外设测试。

## 目录

| 路径 | 说明 |
| --- | --- |
| [LED_Test_cmake](LED_Test_cmake) | 主工程：Astra UI Lite、串口终端、UART/ADC/PWM/蜂鸣器/RGB 测试，CMake + Ninja |
| [LED_Test.ioc2](LED_Test.ioc2) | STM32CubeMX2 配置，生成代码位于 `LED_Test_cmake/generated` |
| [TFT114_Vendor_Test](TFT114_Vendor_Test) | 厂家 ST7789 例程的独立移植，GPIO 模拟 SPI 纯色轮播，用于屏幕对照 |

## 硬件状态

| 项目 | 状态 |
| --- | --- |
| 系统时钟 | 144 MHz（HSI 144 MHz → PSI 144 MHz，Flash 4 WS，ICACHE 开启），协作式任务调度 + DWT `top` 剖析 + IWDG + `__WFI()` 空闲休眠 |
| TFT | SPI1 + `LPDMA1_CH0` 双缓冲乒乓异步刷屏，UI 刷屏 48 MHz，初始化 9 MHz，实测正常 |
| 旋钮 / 按键 | 旋钮两相 PA8、PB14（EXTI），旋钮按键与 USER 键轮询消抖 |
| UART | USART2（PA11/PA12）为调试终端；USART1、UART4、UART5 可在屏幕或终端中启停与调参 |
| ADC / PWM / 蜂鸣器 / RGB | 已测试 |
| 外部 SPI Flash | `PY25Q128HA`（PUYA 16 MiB，SPI2 18 MHz Fast Read，PB10/PA7/PB2 + CS PB1），存储全量 20,992 字 `Maple Mono CN` 20×20 汉字库（`1.20 MiB`），支持中/英双语实时切换与非阻塞 4 KiB 擦写校验 |

## 构建与烧录

需要 STM32CubeCLT 1.21（`/opt/ST/STM32CubeCLT_1.21.0`）、3.30 以上的 CMake（脚本优先使用 CLion 自带版本）以及 STM32CubeIDE 自带的 OpenOCD。

```sh
cd LED_Test_cmake
./build_c5.sh            # 构建
./build_c5.sh --flash    # 构建并烧录
```

## 文档

- [Astra UI Lite 与串口终端](LED_Test_cmake/docs/Astra_UI_与串口终端.md)：交互特性、外设菜单、终端命令、渲染机制与主机端测试
- [TFT 屏幕接线与驱动](LED_Test_cmake/docs/TFT_屏幕接线与驱动.md)：原理图、引脚、复位时序与 SPI 配置
