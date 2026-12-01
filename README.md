# STM32C5 NEKOLAB

**一块「自带彩屏与交互底座」的 STM32C5 迷你核心板（SOM）——插上底板是开箱即学的 Mini 开发板，拔下底板画颗板对板（BTB）连接器，它就能直接装进你的项目当嵌入式主控。**

[![MCU](https://img.shields.io/badge/MCU-STM32C542CCU6%20%40%20144MHz-03234B?style=flat-square)](https://www.st.com/)
[![Hardware](https://img.shields.io/badge/Core%20Board-V1.1%20%C2%B7%2047.5%C3%9719.4mm-111827?style=flat-square)](#硬件资源分布核心板-v11)
[![Display](https://img.shields.io/badge/Display-1.14%22%20ST7789V%20TFT%20(60FPS)-2EA44F?style=flat-square)](STM32C5_NEKOLAB/firmware/docs/TFT_屏幕接线与驱动.md)
[![Flash](https://img.shields.io/badge/SPI%20Flash-16%20MiB%20%2B%2020992%20CN%20Glyphs-F59E0B?style=flat-square)](STM32C5_NEKOLAB/firmware/docs/Astra_UI_与串口终端.md)
[![Interface](https://img.shields.io/badge/Expansion-2%C3%9712P%20BTB%20%C2%B7%20CAN%20FD%20%C2%B7%20I3C-6366F1?style=flat-square)](#板对板btb扩展接口定义)
[![Build](https://img.shields.io/badge/Build-CMake%20%2B%20Ninja-064F8C?style=flat-square)](#快速开始)

| 正面（1.14" TFT · 蜂鸣器 · RGB · USER 键 · UART1 / I2C1） | 背面（STM32C542 · 拨轮 · 双 12P BTB · Type-C · UART5） |
| :---: | :---: |
| ![STM32C5 核心板 V1.1 正面 3D 视图](STM32C5_NEKOLAB/docs/assets/board-v1.1-front.png) | ![STM32C5 核心板 V1.1 背面 3D 视图](STM32C5_NEKOLAB/docs/assets/board-v1.1-back.png) |

---

## 为什么做这块板子？

传统嵌入式开发板往往存在两难：

- **最小系统板太“秃”**：只有芯片和排针，想显示个参数、调个菜单，得先飞一堆杜邦线接屏幕、接旋钮、调字库，还没开始学核心业务就已经劝退；
- **全功能大开发板太“重”**：板子大而固定，学完就吃灰，根本塞不进自己的机器人、数控电源、桌面仪器或毕设作品里。

**STM32C5 NEKOLAB** 采用 **「高集成度交互核心板 + 板对板（BTB）扩展底板」** 架构，把学习与项目落地打通：

| 使用形态 | 面向场景 | 你直接获得什么 |
| --- | --- | --- |
| **形态 1：核心板 + 配套底板**<br>（Mini 学习 / 验证开发板） | 初学者入门、高校实验、尝鲜新一代 STM32C5 架构 | 告别杜邦线地狱，通电即学。自带完整出厂固件与源码，覆盖时钟、DMA 刷屏、编码器、ADC 过采样、PWM、多路 UART、SPI Flash、CLI 终端与裸机任务调度。 |
| **形态 2：独立核心板 + 自定义底板**<br>（嵌入式项目主控 / SOM） | 电赛、毕设、机器人、桌面工具、产品原型快速验证 | 拔掉底板，在自己的业务 PCB 上放两颗 **0.8 mm 间距 12P BTB 连接器**，把核心板往上一扣：省去高密度 MCU/电源/屏幕电路与焊接，项目瞬间自带 **144 MHz 主控 + 彩屏 + 旋钮 + 16 MiB 字库 Flash + 现成双语菜单框架**。 |

---

## 硬件资源分布（核心板 V1.1）

核心板尺寸仅 **47.5 × 19.4 mm**（1.6 mm 板厚，黑油沉金，约 U 盘大小），提供完整 [3D STEP 模型](STM32C5_NEKOLAB/hardware/3d/STM32C5_NEKOLAB_V1.1.step.zip) 与 [嘉立创 SMT 优化版 BOM](STM32C5_NEKOLAB/hardware/BOM_STM32C5_NEKOLAB_V1.1_SMT.csv)（0402 阻容已全线对齐基础库）。

![STM32C5 核心板 V1.1 硬件资源分布](STM32C5_NEKOLAB/docs/assets/hardware-overview.png)

1. **STM32C542CCU6 主控芯片** — ARM Cortex-M33 内核，最高 144 MHz 主频，UFQFPN48 封装，支持双 Bank Flash（RWW 读同时写）与外置 24 MHz 晶振
2. **16 MiB SPI NOR Flash** — 兼容 `GD25Q128` / `PY25Q128HA`（SPI2 @ 18 MHz），内置全量 20,992 汉字库仅占 `1.20 MiB`（7.5%），剩余约 `14.8 MiB` 可自由存放图标、音频或日志
3. **TPT1044VQ CAN FD 收发器** — 板载高速 CAN FD 收发器（接 `PB8 / PB9` FDCAN1）并集成 120 Ω 终端电阻，BTB 直接输出 `CANL / CANH` 差分总线
4. **双 12-Pin 板对板（BTB）扩展接口** — 2 × `HC-PBB08-2-12`（0.8 mm 间距，共 24 Pin），插底板作学习开发板、拔底板扣入自定义 PCB 直接作为项目主控
5. **Type-C 16-Pin 接口（Monitor / Debug / SWD）** — 集成 5V 供电（经 `TLV75533` 稳压至 3.3V）、`USART2` 调试串口与 `SBU` SWD 烧录调试通道
6. **BOOT 按键** — 侧按轻触开关（`PH2 / BOOT0`），按住上电或复位可进入芯片内置 Bootloader 模式
7. **RST 复位按键** — 侧按硬件复位开关（`NRST`），一键重启系统
8. **UART5 快插接口（GH1.25-4P）** — 背面直出卧贴 4P 接口（`5V / GND / TX / RX`，`PB13 / PB12`），无需底板即可外接串口设备
9. **SIQ-02FVS3 旋转按压拨轮编码器** — 侧出式物理旋钮（`PA8 / PB14 / PB15`），支持正交旋转导航（带速度自适应加速度）与按压确认
10. **1.14 英寸 ST7789V IPS 彩屏** — 240×135 分辨率焊接式 13P FPC，48 MHz SPI1 + `LPDMA1` 双缓冲异步刷屏，支持约 60 FPS 物理弹簧动效 UI
11. **4 kHz 无源蜂鸣器** — `PB3` + MOS 驱动，支持 200–8000 Hz 自定义音调、多套开机旋律、旋钮按键微音效与七阶钢琴彩蛋
12. **RGB 全彩灯与状态绿灯** — `XL-1615RGBC-2812B` 可编程 RGB（`PE2`）+ 用户状态绿灯（`PC13`），支持颜色与 0–100% 亮度无级调节
13. **USER 用户按键** — 正面右下角轻触按键（`PC14`），默认短按返回 / 取消回滚、长按一键回首页或进待机仪表盘
14. **UART1 快插接口（GH1.25-4P）** — 正面左上直出卧贴 4P 接口（`RX / TX / GND / 5V`，`PA10 / PA9`），支持在线改波特率与帧格式
15. **I2C1 快插接口（GH1.25-3P）** — 正面左下直出卧贴 3P 接口（`GND / SDA / SCL`，`PB7 / PB6`），方便直连各类 I2C 传感器模块

---

## 板对板（BTB）扩展接口定义

如果你想把核心板直接当作自己项目的嵌入式主控，只需在自定义底板上放置两颗配套板对板连接器（母座参考型号：**`HC-PBB08-2-12-F-H3.0-G1-R-P-04`**，0.8 mm 间距，2×6 = 12 Pin，合高 3.0 mm），并直接导入仓库中的 [3D STEP 模型（V1.1）](STM32C5_NEKOLAB/hardware/3d/STM32C5_NEKOLAB_V1.1.step.zip) 进行精准定位与外壳结构干涉检查。

![板对板（BTB）连接器引脚定义](STM32C5_NEKOLAB/docs/assets/btb-pinout.png)

### BTB 1（底板 `CN1` / 核心板 `CN2`）

| Pin | 信号 | MCU 引脚 | 说明 | Pin | 信号 | MCU 引脚 | 说明 |
| :---: | --- | :---: | --- | :---: | --- | :---: | --- |
| **1** | `NC` | — | 预留空脚 | **2** | `MOSFET` | `PA15` | 通用控制 / MOS 驱动输出 |
| **3** | `USART1_RX` | `PA10` | 串口 1 接收 | **4** | `SPI2_SCK` | `PB10` | SPI2 时钟（与板载 Flash 共用总线） |
| **5** | `USART1_TX` | `PA9` | 串口 1 发送 | **6** | `SPI2_MOSI` | `PB2` | SPI2 主出从入 |
| **7** | `USART2_RX` | `PA12` | 串口 2 接收（默认 CLI 终端） | **8** | `SPI2_CS2` | `PB0` | 外部 SPI2 独立片选（与 Flash 片选 `PB1` 独立） |
| **9** | `USART2_TX` | `PA11` | 串口 2 发送（默认 CLI 终端） | **10** | `SPI2_MISO` | `PA7` | SPI2 主入从出 |
| **11** | `5.0V` | — | 5 V 电源输入/输出 | **12** | `GND` | — | 公共地 |

### BTB 2（底板 `CN2` / 核心板 `CN3`）

| Pin | 信号 | MCU 引脚 | 说明 | Pin | 信号 | MCU 引脚 | 说明 |
| :---: | --- | :---: | --- | :---: | --- | :---: | --- |
| **1** | `ADC1_IN2` | `PA2` | 12-bit ADC 模拟输入（支持 16× 过采样） | **2** | `PWM` | `PC15` | TIM12 硬件 PWM 输出（100 Hz – 50 kHz） |
| **3** | `I2C1_SCL` | `PB6` | I2C1 时钟 | **4** | `I3C1_SCL` | `PB4` | 新一代 I3C1 时钟 |
| **5** | `I2C1_SDA` | `PB7` | I2C1 数据 | **6** | `I3C1_SDA` | `PB5` | 新一代 I3C1 数据 |
| **7** | `CANL` | `PB8`（经 U4） | CAN FD 差分总线低（板载 `TPT1044VQ` 输出） | **8** | `UART4_RX` | `PA1` | 串口 4 接收 |
| **9** | `CANH` | `PB9`（经 U4） | CAN FD 差分总线高（板载 `TPT1044VQ` 输出） | **10** | `UART4_TX` | `PA0` | 串口 4 发送 |
| **11** | `5.0V` | — | 5 V 电源输入/输出 | **12** | `GND` | — | 公共地 |

> [!TIP]
> 核心板已板载 `TPT1044VQ-DFCR-S` CAN FD 收发器及 120 Ω 终端电阻，自定义底板可直接将 BTB 2 的 `CANL / CANH` 引出至端子或总线，无需再额外串联 CAN 收发芯片。

### 板载 GH1.25 卧贴快插接口（核心板 V1.1 直出）

| 位置 | 丝印名称 | 规格 | 引脚顺序（按板载丝印） | 对应 MCU 引脚 |
| :---: | :---: | :---: | --- | :---: |
| 正面左上 | `UART1` | GH1.25-4P | `RX` / `TX` / `GND` / `5V` | `PA10` / `PA9` |
| 正面左下 | `I2C1` | GH1.25-3P | `GND` / `SDA` / `SCL` | `PB7` / `PB6` |
| 背面右侧 | `UART5` | GH1.25-4P | `5V` / `GND` / `TX` / `RX` | `PB13` / `PB12` |

---

## 出厂参考固件 & 二次开发底座

本仓库提供的不只是“点灯例程”，而是一套**开箱即用、可直接裁剪进自己项目的纯 C 准量产级软件底座**（详见 [Astra UI Lite 与串口终端文档](STM32C5_NEKOLAB/firmware/docs/Astra_UI_与串口终端.md)）：

### 1. 丝滑交互 UI 框架（Astra UI Lite 纯 C 移植）
- **~60 FPS 物理弹簧动效**：二阶弹簧驱动的「果冻光标」、全局机械里程表垂直滚字数字、跑道胶囊开关、沙漏幕布转场、顶部滑入信息条与模态双按钮确认弹窗。
- **旋钮速度自适应**：慢拨步进 `1` 精准调参，快速同向连拨自动加速，按返回键可静默回滚原值。
- **全量中 / 英双语热切换**：外置 16 MiB Flash 存储 `Maple Mono CN` **20,992 个常用汉字**（20×20 点阵）+ 64 槽 RAM LRU 缓存，中英文实时切换无需重启。
- **2×2 待机仪表盘**：实时同屏监控 ADC 电压、PWM、RGB 亮度与运行时间。

### 2. 开箱即用的外设范例与硬件自检工具
- **ADC 实时示波器（PA2）**：16× 硬件过采样 + `VREFINT` 真基准校准，64 点实时波形，支持 `0–3.3V` / `AUTO` 自动缩放与 `HOLD` 冻屏。
- **可调 PWM 信号源（PC15）**：100 Hz – 50 kHz 真硬件调频 + 0–100% 占空比实时调节。
- **4 路 UART 调试仪**：`USART1` / `USART2` / `UART4` / `UART5` 独立启停、在线改波特率（9600–921600）与帧格式（`8N1/8E1/8O1/8N2`）、一键试发与流量统计。
- **声光外设 & 互动彩蛋**：RGB 全彩灯亮度/色相调节、200–8000 Hz 自定义蜂鸣器、6 种开机旋律（大疆/电调/三和弦等），以及带琴键物理下压动效和飘升音符的 **Do–Si 七阶小钢琴彩蛋**。
- **屏幕与 Flash 压测**：彩条、15 档灰阶、像素网格、48 MHz 全屏/隔行 FPS 帧率测试，以及外置 Flash JEDEC/UID 识别与非阻塞 4 KiB 擦写校验。

### 3. 工程级底层架构（可直接带入真实项目）
- **双端联动串口终端**：USART2（`115200 8N1`，`neko>`）运行静态分配的 **Embedded CLI**（支持 Tab 补全与命令历史），与屏幕状态实时同步，支持 `ui` 远程导航屏幕。
- **裸机协作式调度 + `top` 性能剖析**：基于 Cortex-M33 `DWT->CYCCNT` 精确统计各任务微秒级耗时与 CPU%，屏端与串口 `top` 均可实时查看。
- **全链路去阻塞与零堆内存**：SPI1 `LPDMA1_CH0` 双缓冲乒乓 + 脏区局部刷屏、静态对象池（零 `malloc` 菜单树）、硬件看门狗（IWDG）+ `__WFI()` 智能空闲休眠。
- **双 Bank RWW 无感掉电保存**：利用 STM32C542 双 Bank 读同时写特性，参数磨损均衡保存在 Bank 2 末页——落盘不卡 UI，且重烧固件后配置依然保留。
- **硬件级 OTP 防克隆溯源**：支持基于 96-bit 芯片硅片 UID 绑定的产线一次性写号与硬件永久锁定（配套 [provision_sn.py](STM32C5_NEKOLAB/firmware/scripts/provision_sn.py)），在「关于本机」可直接查看 SN、批次与硅片 UID。
- **主机端自动化回归测试**：无需硬件即可在 PC 上编译运行 UI 导航、状态回滚与转场回归测试。

---

## 仓库目录结构

```text
STM32C5_Project/
├── README.md
└── STM32C5_NEKOLAB/
    ├── STM32C5_NEKOLAB.ioc2       # STM32CubeMX2 硬件引脚与外设配置
    ├── firmware/                  # 主固件工程（CMake + Ninja，目标 stm32c5_nekolab，推荐由此开始二次开发）
    │   ├── main.c                 # 协作式裸机任务调度、编码器 EXTI、IWDG 与 __WFI() 休眠
    │   ├── tft_test.c             # ST7789V 48 MHz SPI1 + LPDMA 双缓冲异步驱动
    │   ├── app/                   # 应用层模块（UI、串口 CLI、外设抽象、双 Bank 掉电存储、外置 Flash/字库、OTP 溯源）
    │   ├── third_party/           # 纯 C 移植的 Astra UI Lite、U8g2 与 Embedded CLI
    │   ├── scripts/               # 工具链脚本（字体转换、串口烧录中文字库、OTP 产线写号）
    │   ├── tests/                 # 主机端（PC）UI 自动化回归测试套件
    │   └── docs/                  # 深入开发文档（UI 与终端、TFT 接线与驱动）
    ├── hardware/                  # 硬件开源文件（STM32C5 NEKOLAB V1.1 3D STEP 模型 + 嘉立创 SMT 优化版 BOM）
    └── docs/assets/               # 开源主页 3D 渲染图与 BTB 引脚定义图
```

---

## 快速开始

### 1. 环境准备

- **STM32CubeCLT 1.21+**（默认查找 `/opt/ST/STM32CubeCLT_1.21.0`）
- **CMake ≥ 3.30** 与 **Ninja**（脚本优先自动识别 CLion 自带版本）
- **OpenOCD**（支持 STM32C5 系列，默认使用 STM32CubeIDE 内置版本）

### 2. 编译与烧录固件

```sh
cd STM32C5_NEKOLAB/firmware
./build_c5.sh            # 仅编译
./build_c5.sh --flash    # 编译并通过 OpenOCD 烧录至核心板
```

### 3. 烧录外置 20×20 全量中文字库（首次使用）

将核心板 USART2 串口连接到电脑（115200 8N1），执行串口字库烧录脚本（约 60–75 秒，CRC32 逐页校验，烧完即生效无需重启）：

```sh
cd STM32C5_NEKOLAB/firmware
python3 scripts/flash_cn_font.py \
  --ttf /path/to/MapleMonoNormal-NF-CN-Medium.ttf \
  --port /dev/cu.usbmodemXXXX
```

### 4. 连接串口调试终端

使用任意串口工具连接 USART2（`115200, 8N1`），输入 `help` 查看全部命令：

```text
neko> status          # 查看整机状态、SN、ADC/PWM/RGB/Flash 与 DMA 状态
neko> top             # 实时查看各任务微秒级耗时与 CPU 占用率
neko> uart 1 on       # 启停或配置扩展串口（支持 1 / 2 / 4 / 5）
neko> ui next         # 从电脑端远程操控屏幕导航
```

### 5. 运行主机端 UI 回归测试（无需开发板）

```sh
cd STM32C5_NEKOLAB/firmware
cmake -S tests -B build/ui-host -G Ninja
cmake --build build/ui-host
ctest --test-dir build/ui-host --output-on-failure
```

---

## 延伸文档

- [Astra UI Lite 与串口终端详解](STM32C5_NEKOLAB/firmware/docs/Astra_UI_与串口终端.md)：交互手势、全部菜单功能、终端命令集、双 Bank 掉电存储与裸机调度架构
- [板载 1.14 英寸 TFT 接线与驱动说明](STM32C5_NEKOLAB/firmware/docs/TFT_屏幕接线与驱动.md)：原理图、引脚定义、ST7789V 复位时序与 48 MHz SPI 配置要点

---

## 致谢

本项目固件部分组件基于以下优秀开源项目移植与构建：

- [oled-ui-astra-lite](https://github.com/AstraThreshold/oled-ui-astra-lite) — 灵动的嵌入式菜单交互与动画灵感来源
- [U8g2](https://github.com/olikraus/u8g2) — 轻量级单色图形渲染底层
- [embedded-cli](https://github.com/funbiscuit/embedded-cli) — 零动态分配的嵌入式命令行终端
- [Maple Mono](https://github.com/subframe7536/maple-font) — 高颜值等宽中英文字体
