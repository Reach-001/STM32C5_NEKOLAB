# STM32C542 1.14 英寸 TFT 厂家例程独立测试

本工程移植金逸晨提供的 `1.14TFT(IPS)-spi-ST7789.c` 中的 `TFT_init()` 和 `TFT_full()`。随附代码对应 GMT114-02 模块，板上面板此前按 Wisevision N114-2413THBIG01-H13 核对。例程保留原始的初始化命令、RGB565 格式、反显关闭和竖屏地址窗口。测试把厂家例程的纯色停留延长到约 1.5 秒，方便观察。所用命令表属于随附样例，N114 料号当前批次的厂家初始化表仍待确认。

工程使用 STM32C542 的 48 MHz 复位时钟。GPIO 模拟 SPI，SCL 空闲为低，SDA 高位先发。使用 DWT 为数据建立和时钟高电平各留至少 500 ns。USART2 只用于输出测试进度，115200 8N1。串口的 `frame sent` 表示程序完成了 GPIO 发送。

| C5 引脚 | 屏信号 |
| --- | --- |
| PA3 | RESET |
| PA4 | SDA |
| PA5 | SCL |
| PA6 | DC |

板上 CS 由 R15 固定下拉。原厂家例程有 GPIO 控制 CS，每个命令或数据字节发送时拉低，发送完后拉高。本板测试沿用固定低电平的硬件接法。

## 构建和烧录

将 STM32CubeCLT 的 GNU Arm 工具链加入 PATH。用 CMake 和 Ninja 构建，在工程目录执行以下命令。烧录脚本优先选用 STM32CubeIDE 自带的 OpenOCD。

```sh
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake
cmake --build build
./flash_c5.sh
```

上电后预期循环显示红、绿、蓝、白。正常情况下，串口会循环打印 `TFT114: red frame sent` 等四条消息。可通过 SWD 读取 ELF 符号 `tft114_frames_sent`，观察它是否持续增加。

## 实板结果

2026 年 11 月 23 日，使用现有 R15 下拉接法烧录并校验成功。用户确认实物可见纯色轮播。此结果覆盖当前面板、接线及本测试的 GPIO 模拟 SPI 路径。测试结束后板上继续运行本例程。

## 恢复测试前的板载固件

实机烧录前备份的 256 KiB Flash 位于本机的 `backup/previous_flash.bin`。备份用两次独立 SWD 读回做过逐字节核对。在工程目录运行以下命令可恢复原板载固件。

```sh
arm-none-eabi-objcopy -I binary -O ihex --change-addresses 0x08000000 \
  backup/previous_flash.bin backup/previous_flash.hex
./flash_c5.sh backup/previous_flash.hex
```
