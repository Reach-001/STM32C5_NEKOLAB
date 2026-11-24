/**
 * @file    tft_probe.c
 * @brief   ST7789 全 GRAM 填充探测（屏幕排查记录中的实验 0）
 * @date    2026-11-23
 * @note    目的：把"屏或连线损坏"与"窗口坐标、旋转参数不对"彻底分开。
 *          做法是放弃 40-279 / 53-187 的可见窗口，直接写满控制器 240x320
 *          的整块 GRAM，并依次轮播四种标准旋转加 0x70 变体。
 *          初始化表沿用 tft_test.c 中那张已验证的表，只把窗口换成整块 GRAM、
 *          把 0x21 反显换成 0x20 关反显，保证可见性只受窗口参数影响。
 */

#include "tft_probe.h"
#include "mx_gpio_default.h"
#include "mx_spi1.h"
#include "tft_test.h"

#include <stddef.h>

enum
{
  ST7789_SLPOUT = 0x11,
  ST7789_INVOFF = 0x20,
  ST7789_DISPON = 0x29,
  ST7789_CASET = 0x2A,
  ST7789_RASET = 0x2B,
  ST7789_RAMWR = 0x2C,
  ST7789_MADCTL = 0x36,
  ST7789_COLMOD = 0x3A,
  ST7789_PORCTRL = 0xB2,
  ST7789_GCTRL = 0xB7,
  ST7789_VCOMS = 0xBB,
  ST7789_VDVVRHEN = 0xC2,
  ST7789_VRHS = 0xC3,
  ST7789_VDVSET = 0xC4,
  ST7789_FRCTRL2 = 0xC6,
  ST7789_PWCTRL1 = 0xD0,
  ST7789_PVGAMCTRL = 0xE0,
  ST7789_NVGAMCTRL = 0xE1,
  ST7789_COLMOD_RGB565 = 0x05,
  /* 控制器 GRAM 实际尺寸为 240x320，可见区只有 135x240，写满整块才不受偏移影响 */
  GRAM_COLUMNS = 240,
  GRAM_ROWS = 320,
  PROBE_RESET_PULSE_MS = 100,  ///< 硬件复位低电平宽度（数据手册 §7.4.5 要求 >=10us）
  PROBE_RESET_WAIT_MS = 200,   ///< 复位释放到首条命令的等待（要求 >=120ms）
  PROBE_SLPOUT_WAIT_MS = 120,  ///< 退出睡眠到其余配置的等待
  PROBE_HOLD_MS = 2000,        ///< 每种旋转的停留时间，便于肉眼观察
  PROBE_SPI_TIMEOUT_MS = 10
};

typedef enum
{
  PROBE_IDLE,
  PROBE_RESET_LOW,
  PROBE_RESET_HIGH_WAIT,
  PROBE_SLEEP_OUT,
  PROBE_CONFIG_WAIT,
  PROBE_FILL,
  PROBE_HOLD
} probe_phase_t;

typedef struct
{
  uint8_t madctl;      ///< 本轮使用的 MADCTL 值
  uint16_t color;      ///< 本轮填充色（RGB565；已关反显，所见即所写）
  const char *banner;  ///< 本轮开始时上报的串口信息
} probe_step_t;

/* 0x00/0x60/0xA0/0xC0 是 135x240 面板的四种标准旋转；0x70 比 0x60 多一个 ML 位，
   工程原驱动用的正是它，一并放进来做对照 */
static const probe_step_t probe_steps[] = {
  {0x00U, 0xFFFFU, "TFT probe 1/5: MADCTL=0x00, full GRAM WHITE\r\n"},
  {0x60U, 0xF800U, "TFT probe 2/5: MADCTL=0x60, full GRAM RED\r\n"},
  {0xA0U, 0x07E0U, "TFT probe 3/5: MADCTL=0xA0, full GRAM GREEN\r\n"},
  {0xC0U, 0x001FU, "TFT probe 4/5: MADCTL=0xC0, full GRAM BLUE\r\n"},
  {0x70U, 0xFFE0U, "TFT probe 5/5: MADCTL=0x70, full GRAM YELLOW\r\n"}
};

#define PROBE_STEP_COUNT (sizeof(probe_steps) / sizeof(probe_steps[0]))

/* 与 tft_test.c 的初始化表保持一致（去掉 MADCTL/COLMOD/反显/显示开关，
   这几条由本模块按轮次自行发送），使两边的 porch、VCOM 和 Gamma 完全相同 */
static const struct
{
  uint8_t command;
  uint8_t count;
  uint8_t data[14];
} probe_setup[] = {
  {ST7789_PORCTRL, 5U, {0x0C, 0x0C, 0x00, 0x33, 0x33}},
  {ST7789_GCTRL, 1U, {0x35}},
  {ST7789_VCOMS, 1U, {0x32}},
  {ST7789_VDVVRHEN, 2U, {0x01, 0xFF}},
  {ST7789_VRHS, 1U, {0x15}},
  {ST7789_VDVSET, 1U, {0x20}},
  {ST7789_FRCTRL2, 1U, {0x0F}},
  {ST7789_PWCTRL1, 2U, {0xA4, 0xA1}},
  {ST7789_PVGAMCTRL, 14U, {0xD0, 0x08, 0x0E, 0x09, 0x09, 0x05, 0x31, 0x33,
                           0x48, 0x17, 0x14, 0x15, 0x31, 0x34}},
  {ST7789_NVGAMCTRL, 14U, {0xD0, 0x08, 0x0E, 0x09, 0x09, 0x15, 0x31, 0x33,
                           0x48, 0x17, 0x14, 0x15, 0x31, 0x34}}
};

static probe_phase_t phase;
static uint32_t phase_at;
static size_t step;
static uint16_t row;
static bool spi_needs_reinit;
static uint8_t row_pixels[GRAM_COLUMNS * 2U];

/**
 * @brief   向面板发送一条命令及其参数
 * @param[in] command 命令字
 * @param[in] args    参数缓冲区，可为 NULL
 * @param[in] count   参数字节数，0 表示纯命令
 * @return  true: 发送成功, false: SPI 传输失败
 * @note    DC 为低表示命令，为高表示参数或像素。发完参数后 DC 保持为高，
 *          后续像素数据可以直接续发。
 */
static bool probe_command(uint8_t command, const uint8_t *args, size_t count)
{
  hal_spi_handle_t *spi = mx_spi1_gethandle();
  HAL_GPIO_WritePin(TFT_DC_PORT, TFT_DC_PIN, HAL_GPIO_PIN_RESET);
  if (HAL_SPI_Transmit(spi, &command, 1U, PROBE_SPI_TIMEOUT_MS) != HAL_OK)
  {
    return false;
  }
  if (count == 0U)
  {
    return true;
  }

  HAL_GPIO_WritePin(TFT_DC_PORT, TFT_DC_PIN, HAL_GPIO_PIN_SET);
  return HAL_SPI_Transmit(spi, args, (uint32_t)count, PROBE_SPI_TIMEOUT_MS) == HAL_OK;
}

/**
 * @brief   把窗口设成整块 GRAM 并进入 RAMWR
 * @return  true: 成功, false: SPI 传输失败
 * @note    CASET/RASET 各 4 字节、高字节在前（数据手册 §9.2.12/§9.2.13）。
 *          CASET = 0..239, RASET = 0..319，与可见区无关。
 */
static bool probe_open_full_gram(void)
{
  const uint8_t columns[] = {0U, 0U, (uint8_t)((GRAM_COLUMNS - 1) >> 8U), (uint8_t)(GRAM_COLUMNS - 1)};
  const uint8_t rows[] = {0U, 0U, (uint8_t)((GRAM_ROWS - 1) >> 8U), (uint8_t)(GRAM_ROWS - 1)};

  if (!probe_command(ST7789_CASET, columns, sizeof(columns))
      || !probe_command(ST7789_RASET, rows, sizeof(rows))
      || !probe_command(ST7789_RAMWR, NULL, 0U))
  {
    return false;
  }
  HAL_GPIO_WritePin(TFT_DC_PORT, TFT_DC_PIN, HAL_GPIO_PIN_SET);
  return true;
}

/**
 * @brief   用单色填满一整行行缓冲
 * @param[in] color RGB565 颜色值
 * @note    RGB565 高字节先发，与 ST7789 的 16 位像素写入顺序一致。
 */
static void probe_fill_row(uint16_t color)
{
  const uint8_t upper = (uint8_t)(color >> 8U);
  const uint8_t lower = (uint8_t)color;
  for (size_t i = 0U; i < sizeof(row_pixels); i += 2U)
  {
    row_pixels[i] = upper;
    row_pixels[i + 1U] = lower;
  }
}

/**
 * @brief   异常退出：拉低复位、作废驱动状态、标记 SPI 需要重建
 */
static void probe_abort(void)
{
  HAL_GPIO_WritePin(TFT_RST_PORT, TFT_RST_PIN, HAL_GPIO_PIN_RESET);
  tft_test_invalidate();
  spi_needs_reinit = true;
  phase = PROBE_IDLE;
}

/**
 * @brief   启动一轮探测
 * @return  true: 已启动, false: 探测或原驱动正在占用 SPI1
 */
bool tft_probe_start(void)
{
  if ((phase != PROBE_IDLE) || !tft_test_idle())
  {
    return false;
  }

  step = 0U;
  phase = PROBE_RESET_LOW;
  return true;
}

/**
 * @brief   探测是否仍在进行
 * @return  true: 占用中
 */
bool tft_probe_busy(void)
{
  return phase != PROBE_IDLE;
}

/**
 * @brief   探测状态机，需在主循环中反复调用
 * @return  需要上报的串口信息，无信息时返回 NULL
 * @note    每行 480 字节分一次发送，9MHz 下约 0.43ms，远小于 10ms 的 HAL 超时；
 *          整块 GRAM 共 320 行，合计约 145ms。五种旋转全部跑完约 13 秒。
 */
const char *tft_probe_poll(void)
{
  const uint32_t now = HAL_GetTick();
  switch (phase)
  {
    case PROBE_IDLE:
      return NULL;

    case PROBE_RESET_LOW:
      HAL_GPIO_WritePin(TFT_RST_PORT, TFT_RST_PIN, HAL_GPIO_PIN_RESET);
      if (spi_needs_reinit)
      {
        mx_spi1_deinit();
        if (mx_spi1_init() == NULL)
        {
          probe_abort();
          return "TFT probe: SPI init failed\r\n";
        }
        spi_needs_reinit = false;
      }
      phase_at = HAL_GetTick();
      phase = PROBE_RESET_HIGH_WAIT;
      return NULL;

    case PROBE_RESET_HIGH_WAIT:
      if (now - phase_at >= PROBE_RESET_PULSE_MS)
      {
        HAL_GPIO_WritePin(TFT_RST_PORT, TFT_RST_PIN, HAL_GPIO_PIN_SET);
        phase_at = HAL_GetTick();
        phase = PROBE_SLEEP_OUT;
      }
      return NULL;

    case PROBE_SLEEP_OUT:
      if (now - phase_at >= PROBE_RESET_WAIT_MS)
      {
        if (!probe_command(ST7789_SLPOUT, NULL, 0U))
        {
          probe_abort();
          return "TFT probe: SPI transfer failed\r\n";
        }
        phase_at = HAL_GetTick();
        phase = PROBE_CONFIG_WAIT;
      }
      return NULL;

    case PROBE_CONFIG_WAIT:
      if (now - phase_at >= PROBE_SLPOUT_WAIT_MS)
      {
        const uint8_t colmod = ST7789_COLMOD_RGB565;
        bool ok = probe_command(ST7789_MADCTL, &probe_steps[step].madctl, 1U)
                  && probe_command(ST7789_COLMOD, &colmod, 1U);
        for (size_t i = 0U; ok && i < sizeof(probe_setup) / sizeof(probe_setup[0]); ++i)
        {
          ok = probe_command(probe_setup[i].command, probe_setup[i].data, probe_setup[i].count);
        }
        /* 关反显：原驱动发的 0x21 会让 0xFFFF 显示成黑色，与串口日志不符 */
        if (!ok
            || !probe_command(ST7789_INVOFF, NULL, 0U)
            || !probe_command(ST7789_DISPON, NULL, 0U)
            || !probe_open_full_gram())
        {
          probe_abort();
          return "TFT probe: SPI transfer failed\r\n";
        }
        probe_fill_row(probe_steps[step].color);
        row = 0U;
        phase = PROBE_FILL;
        return probe_steps[step].banner;
      }
      return NULL;

    case PROBE_FILL:
      if (HAL_SPI_Transmit(mx_spi1_gethandle(), row_pixels, sizeof(row_pixels),
                           PROBE_SPI_TIMEOUT_MS) != HAL_OK)
      {
        probe_abort();
        return "TFT probe: SPI transfer failed\r\n";
      }
      ++row;
      if (row >= GRAM_ROWS)
      {
        phase_at = HAL_GetTick();
        phase = PROBE_HOLD;
      }
      return NULL;

    case PROBE_HOLD:
      if (now - phase_at >= PROBE_HOLD_MS)
      {
        ++step;
        if (step >= PROBE_STEP_COUNT)
        {
          /* 探测改写过 MADCTL 和反显位，作废驱动缓存，下次按 t 会整表重配 */
          tft_test_invalidate();
          phase = PROBE_IDLE;
          return "TFT probe: done\r\n";
        }
        phase = PROBE_RESET_LOW;
      }
      return NULL;
  }
  return NULL;
}
