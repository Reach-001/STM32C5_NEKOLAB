/**
 * @file    tft_measure.c
 * @brief   用万用表逐根核对 TFT 信号线是否通到屏端
 * @date    2026-11-23
 * @note    没有示波器时的替代手段：把 RST、DC、SCLK、MOSI 依次改成 1 Hz 方波，
 *          其余三根保持 0 V。万用表直流档在对应 FPC 焊盘上应读到约 1.6 V 的
 *          平均值（3.3 V × 50%），在其余焊盘上读到 0 V。全程约 40 s，
 *          期间面板被 RESET 拉低或持续收到空闲电平，不会误动作。
 */

#include "tft_measure.h"
#include "mx_gpio_default.h"
#include "mx_spi1.h"
#include "tft_test.h"

#include <stddef.h>

enum
{
  MEASURE_LINE_MS = 10000,       ///< 每根线的测量时长，够万用表读数稳定
  MEASURE_HALF_PERIOD_MS = 500,  ///< 半周期 500ms，即 1 Hz 方波
  /* PA4、PA5、PA3、PA6 在引脚图上分别是 MOSI、SCLK、RST、DC */
  MEASURE_PA4 = 0x0010U,
  MEASURE_PA5 = 0x0020U,
  MEASURE_PA3 = 0x0008U,
  MEASURE_PA6 = 0x0040U
};

typedef struct
{
  uint32_t pin;        ///< 被驱动成方波的 GPIO 引脚
  const char *banner;  ///< 该根线开始时的串口提示
} measure_line_t;

static const measure_line_t measure_lines[] = {
  {MEASURE_PA3, "TFT measure 1/4: RESET(U3-6) 1Hz, others 0V\r\n"},
  {MEASURE_PA6, "TFT measure 2/4: DC(U3-5) 1Hz, others 0V\r\n"},
  {MEASURE_PA5, "TFT measure 3/4: SCLK(U3-4) 1Hz, others 0V\r\n"},
  {MEASURE_PA4, "TFT measure 4/4: MOSI(U3-3) 1Hz, others 0V\r\n"}
};

#define MEASURE_LINE_COUNT (sizeof(measure_lines) / sizeof(measure_lines[0]))

#define MEASURE_ALL_PINS (MEASURE_PA3 | MEASURE_PA4 | MEASURE_PA5 | MEASURE_PA6)

static bool active;
static bool line_started;
static size_t line;
static uint32_t line_started_at;
static uint32_t toggle_at;
static bool level;

/**
 * @brief   把四根 TFT 信号线全部改成普通推挽输出并拉低
 * @return  true: 成功, false: GPIO 配置失败
 * @note    PA4/PA5 原先是 SPI1 的复用功能，必须先 mx_spi1_deinit() 释放，
 *          否则写 GPIO 输出寄存器不会生效。
 */
static bool measure_begin(void)
{
  mx_spi1_deinit();

  hal_gpio_config_t config = {0};
  config.mode        = HAL_GPIO_MODE_OUTPUT;
  config.output_type = HAL_GPIO_OUTPUT_PUSHPULL;
  config.pull        = HAL_GPIO_PULL_NO;
  config.speed       = HAL_GPIO_SPEED_FREQ_LOW;
  config.init_state  = HAL_GPIO_PIN_RESET;

  HAL_RCC_GPIOA_EnableClock();
  return HAL_GPIO_Init(HAL_GPIOA, MEASURE_ALL_PINS, &config) == HAL_OK;
}

/**
 * @brief   收尾：四根线拉低、恢复 SPI1 复用、作废驱动状态
 * @note    mx_spi1_init() 只重配 PA4/PA5，PA3/PA6 保持普通输出低电平，
 *          下一次 tft 请求会按需要重新驱动它们。
 */
static void measure_end(void)
{
  HAL_GPIO_WritePin(HAL_GPIOA, MEASURE_ALL_PINS, HAL_GPIO_PIN_RESET);
  (void)mx_spi1_init();
  tft_test_invalidate();
  active = false;
}

/**
 * @brief   启动测量
 * @return  true: 已启动, false: 驱动正占用 SPI1 或 GPIO 配置失败
 */
bool tft_measure_start(void)
{
  if (active || !tft_test_idle())
  {
    return false;
  }

  if (!measure_begin())
  {
    (void)mx_spi1_init();
    return false;
  }

  line = 0U;
  line_started = false;
  level = false;
  active = true;
  return true;
}

/**
 * @brief   测量是否仍在进行
 * @return  true: 占用中
 */
bool tft_measure_busy(void)
{
  return active;
}

/**
 * @brief   提前结束测量
 */
void tft_measure_stop(void)
{
  if (active)
  {
    measure_end();
  }
}

/**
 * @brief   测量状态机，需在主循环中反复调用
 * @return  需要上报的串口信息，无信息时返回 NULL
 */
const char *tft_measure_poll(void)
{
  if (!active)
  {
    return NULL;
  }

  const uint32_t now = HAL_GetTick();

  /* 进入一根新线：先拉低，等满一个半周期后再起振 */
  if (!line_started)
  {
    HAL_GPIO_WritePin(HAL_GPIOA, measure_lines[line].pin, HAL_GPIO_PIN_RESET);
    line_started_at = now;
    toggle_at = now;
    level = false;
    line_started = true;
    return measure_lines[line].banner;
  }

  if (now - line_started_at >= MEASURE_LINE_MS)
  {
    HAL_GPIO_WritePin(HAL_GPIOA, measure_lines[line].pin, HAL_GPIO_PIN_RESET);
    ++line;
    if (line >= MEASURE_LINE_COUNT)
    {
      measure_end();
      return "TFT measure: done\r\n";
    }
    line_started = false;
    return NULL;
  }

  if (now - toggle_at >= MEASURE_HALF_PERIOD_MS)
  {
    toggle_at = now;
    level = !level;
    HAL_GPIO_WritePin(HAL_GPIOA, measure_lines[line].pin,
                      level ? HAL_GPIO_PIN_SET : HAL_GPIO_PIN_RESET);
  }
  return NULL;
}
