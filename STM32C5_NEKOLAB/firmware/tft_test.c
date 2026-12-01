#include "tft_test.h"
#include "mx_gpio_default.h"
#include "mx_spi1.h"
#include "stm32c5xx_hal_dma.h"
#include "stm32c5xx_ll_spi.h"

#include <stddef.h>

enum
{
  ST7789_SLPOUT = 0x11,
  ST7789_INVON = 0x21,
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
  TFT_WIDTH = LCD_WIDTH,
  TFT_HEIGHT = LCD_HEIGHT,
  TFT_COLUMN_OFFSET = 40,
  TFT_ROW_OFFSET = 53,
  TFT_MADCTL_LANDSCAPE = 0x70,
  TFT_COLMOD_RGB565 = 0x05,
  TFT_RESET_PULSE_MS = 100,
  TFT_RESET_WAIT_MS = 200,
  TFT_SLEEP_OUT_WAIT_MS = 120,
  TFT_SPI_TIMEOUT_MS = 10,
  TFT_COLOR_BARS = 0,
  TFT_RED = 0xF800,
  TFT_GREEN = 0x07E0,
  TFT_BLUE = 0x001F,
  TFT_WHITE = 0xFFFF,
  TFT_BLACK = 0x0000
};

typedef enum
{
  TFT_IDLE,
  TFT_ASSERT_RESET,
  TFT_RELEASE_RESET,
  TFT_EXIT_SLEEP,
  TFT_CONFIGURE,
  TFT_DRAW
} tft_phase_t;

static const uint16_t colors[] = {TFT_RED, TFT_GREEN, TFT_BLUE, TFT_WHITE, TFT_BLACK};
static const char *const frame_messages[] = {
  "TFT: color bars sent\r\n",
  "TFT: red frame sent\r\n",
  "TFT: green frame sent\r\n",
  "TFT: blue frame sent\r\n",
  "TFT: white frame sent\r\n",
  "TFT: black frame sent\r\n"
};

/* The OLED_Test1.0 driver selects this table for its 1.14-inch panel. */
static const struct
{
  uint8_t command;
  uint8_t count;
  uint8_t data[14];
} panel_setup[] = {
  {ST7789_MADCTL, 1U, {TFT_MADCTL_LANDSCAPE}},
  {ST7789_COLMOD, 1U, {TFT_COLMOD_RGB565}},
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
                          0x48, 0x17, 0x14, 0x15, 0x31, 0x34}},
  {ST7789_INVON, 0U, {0U}},
  {ST7789_DISPON, 0U, {0U}}
};

static tft_phase_t phase;
static uint32_t phase_at;
static bool panel_on;
static bool draw_after_setup;
static bool spi_needs_reinit;
static bool ui_bus_fast, ui_bus_fallback;
static uint16_t row;
static size_t pattern;
static uint8_t row_pixels[TFT_WIDTH * 2U];

/* With SPI1 dedicated to the TFT, CS must be held low on the board. */
static bool tft_command(uint8_t command, const uint8_t *args, size_t count)
{
  hal_spi_handle_t *spi = mx_spi1_gethandle();
  HAL_GPIO_WritePin(TFT_DC_PORT, TFT_DC_PIN, HAL_GPIO_PIN_RESET);
  if (HAL_SPI_Transmit(spi, &command, 1U, TFT_SPI_TIMEOUT_MS) != HAL_OK)
  {
    return false;
  }
  if (count == 0U)
  {
    return true;
  }

  HAL_GPIO_WritePin(TFT_DC_PORT, TFT_DC_PIN, HAL_GPIO_PIN_SET);
  return HAL_SPI_Transmit(spi, args, (uint32_t)count, TFT_SPI_TIMEOUT_MS) == HAL_OK;
}

static bool tft_set_window(uint16_t x, uint16_t y, uint16_t width, uint16_t height)
{
  const uint16_t first_column = TFT_COLUMN_OFFSET + x;
  const uint16_t first_row = TFT_ROW_OFFSET + y;
  const uint16_t last_column = first_column + width - 1U;
  const uint16_t last_row = first_row + height - 1U;
  const uint8_t columns[] = {(uint8_t)(first_column >> 8U), (uint8_t)first_column,
                             (uint8_t)(last_column >> 8U), (uint8_t)last_column};
  const uint8_t rows[] = {(uint8_t)(first_row >> 8U), (uint8_t)first_row,
                          (uint8_t)(last_row >> 8U), (uint8_t)last_row};

  if (!tft_command(ST7789_CASET, columns, sizeof(columns))
      || !tft_command(ST7789_RASET, rows, sizeof(rows))
      || !tft_command(ST7789_RAMWR, NULL, 0U))
  {
    return false;
  }
  HAL_GPIO_WritePin(TFT_DC_PORT, TFT_DC_PIN, HAL_GPIO_PIN_SET);
  return true;
}

static bool tft_begin_frame(void)
{
  return tft_set_window(0U, 0U, TFT_WIDTH, TFT_HEIGHT);
}

static void tft_fill_row(void)
{
  const size_t color_count = sizeof(colors) / sizeof(colors[0]);
  const size_t color_index = pattern == TFT_COLOR_BARS
                           ? row * color_count / TFT_HEIGHT : pattern - 1U;
  const uint16_t color = colors[color_index];
  const uint8_t upper_byte = (uint8_t)(color >> 8U);
  const uint8_t lower_byte = (uint8_t)color;
  for (size_t i = 0U; i < sizeof(row_pixels); i += 2U)
  {
    row_pixels[i] = upper_byte;
    row_pixels[i + 1U] = lower_byte;
  }
}

static const char *tft_error(void)
{
  HAL_GPIO_WritePin(TFT_RST_PORT, TFT_RST_PIN, HAL_GPIO_PIN_RESET);
  phase = TFT_IDLE;
  panel_on = false;
  spi_needs_reinit = true;
  ui_bus_fast = false;
  return "TFT: SPI transfer failed\r\n";
}

static hal_dma_handle_t hdma_spi1_tx;
static bool dma_ready;
static bool dma_failed;
static volatile bool spi_dma_active;
static bool pattern_sent_flag;

void LPDMA1_CH0_IRQHandler(void)
{
  DMA_Channel_TypeDef *ch = HAL_DMA_GetLLInstance(&hdma_spi1_tx);
  const uint32_t err_flags = LL_DMA_READ_REG(ch, CSR) & (LL_DMA_FLAG_DTE | LL_DMA_FLAG_ULE | LL_DMA_FLAG_USE);
  HAL_DMA_IRQHandler(&hdma_spi1_tx);
  if (err_flags != 0U)
  {
    LL_SPI_DisableIT_EOT(SPI1);
    LL_SPI_DisableDMAReq_TX(SPI1);
    LL_SPI_Disable(SPI1);
    spi_dma_active = false;
    dma_failed = true;
    dma_ready = false;
  }
}

void SPI1_IRQHandler(void)
{
  if (LL_SPI_IsActiveFlag_EOT(SPI1) != 0U)
  {
    LL_SPI_ClearFlag_EOT(SPI1);
    LL_SPI_ClearFlag_TXTF(SPI1);
    LL_SPI_DisableIT_EOT(SPI1);
    LL_SPI_DisableDMAReq_TX(SPI1);
    LL_SPI_Disable(SPI1);
    spi_dma_active = false;
  }
}

static void tft_dma_init(void)
{
  if (dma_ready || dma_failed) return;

  HAL_RCC_LPDMA1_EnableClock();
  const hal_dma_direct_xfer_config_t cfg = {
    .request = HAL_LPDMA1_REQUEST_SPI1_TX,
    .direction = HAL_DMA_DIRECTION_MEMORY_TO_PERIPH,
    .src_inc = HAL_DMA_SRC_ADDR_INCREMENTED,
    .dest_inc = HAL_DMA_DEST_ADDR_FIXED,
    .src_data_width = HAL_DMA_SRC_DATA_WIDTH_BYTE,
    .dest_data_width = HAL_DMA_DEST_DATA_WIDTH_BYTE,
    .priority = HAL_DMA_PRIORITY_HIGH,
  };
  if (HAL_DMA_Init(&hdma_spi1_tx, HAL_LPDMA1_CH0) != HAL_OK
      || HAL_DMA_SetConfigDirectXfer(&hdma_spi1_tx, &cfg) != HAL_OK)
  {
    dma_failed = true;
    return;
  }

  NVIC_SetPriority(LPDMA1_CH0_IRQn, 4U);
  NVIC_EnableIRQ(LPDMA1_CH0_IRQn);
  NVIC_SetPriority(SPI1_IRQn, 4U);
  NVIC_EnableIRQ(SPI1_IRQn);
  dma_ready = true;
}

bool tft_dma_enabled(void)
{
  return dma_ready;
}

bool tft_dma_busy(void)
{
  return spi_dma_active || (dma_ready && HAL_DMA_GetState(&hdma_spi1_tx) != HAL_DMA_STATE_IDLE);
}

void tft_dma_wait(void)
{
  if (!tft_dma_busy()) return;
  const uint32_t start = HAL_GetTick();
  while (tft_dma_busy())
  {
    if (HAL_GetTick() - start >= 20U)
    {
      LL_SPI_DisableIT_EOT(SPI1);
      LL_SPI_DisableDMAReq_TX(SPI1);
      LL_SPI_Disable(SPI1);
      if (dma_ready) (void)HAL_DMA_Abort(&hdma_spi1_tx);
      spi_dma_active = false;
      break;
    }
  }
}

bool tft_test_take_pattern_sent(void)
{
  const bool sent = pattern_sent_flag;
  pattern_sent_flag = false;
  return sent;
}

bool tft_use_default_bus(void)
{
  tft_dma_wait();
  if (!ui_bus_fast)
  {
    return true;
  }
  ui_bus_fast = false;
  if (HAL_SPI_SetBaudRatePrescaler(mx_spi1_gethandle(), HAL_SPI_BAUD_RATE_PRESCALER_16) != HAL_OK
      || HAL_RCC_SPI1_SetKernelClkSource(HAL_RCC_SPI1_CLK_SRC_PCLK2) != HAL_OK)
  {
    (void)tft_error();
    return false;
  }
  return true;
}

static bool tft_configure_ui_bus(void)
{
  if (ui_bus_fast || ui_bus_fallback)
  {
    tft_dma_init();
    return true;
  }

  // Panel traffic: 144 MHz PSI / 1.5 (PSIK) / 2 = 48 MHz, verified on the board.
  if (HAL_RCC_PSIK_Enable(HAL_RCC_PSIK_DIV1_5) != HAL_OK)
  {
    ui_bus_fallback = true;
    tft_dma_init();
    return true;
  }
  if (HAL_SPI_SetBaudRatePrescaler(mx_spi1_gethandle(), HAL_SPI_BAUD_RATE_PRESCALER_2) != HAL_OK
      || HAL_RCC_SPI1_SetKernelClkSource(HAL_RCC_SPI1_CLK_SRC_PSIK) != HAL_OK)
  {
    ui_bus_fallback = true;
    (void)tft_error();
    return false;
  }
  ui_bus_fast = true;
  tft_dma_init();
  return true;
}

void tft_test_prepare(void)
{
  if (phase == TFT_IDLE && !panel_on)
  {
    draw_after_setup = false;
    phase = TFT_ASSERT_RESET;
  }
}

bool tft_test_ready(void)
{
  return panel_on && phase == TFT_IDLE;
}

bool tft_test_needs_cpu(void)
{
  return phase == TFT_ASSERT_RESET || phase == TFT_DRAW;
}

bool tft_write_rgb565_async(uint16_t x, uint16_t y, uint16_t width, uint16_t height, const uint8_t *pixels)
{
  if (!tft_test_ready() || pixels == NULL || width == 0U || height == 0U || height > 8U
      || (uint32_t)x + width > TFT_WIDTH || (uint32_t)y + height > TFT_HEIGHT)
  {
    return false;
  }
  if (tft_dma_busy())
  {
    return false;
  }
  if (!tft_configure_ui_bus())
  {
    return false;
  }

  const uint32_t bytes = (uint32_t)width * height * 2U;
  if (!tft_set_window(x, y, width, height))
  {
    ui_bus_fallback = true;
    (void)tft_error();
    return false;
  }

  if (dma_ready)
  {
    HAL_GPIO_WritePin(TFT_DC_PORT, TFT_DC_PIN, HAL_GPIO_PIN_SET);
    LL_SPI_DisableDMAReq_TX(SPI1);
    LL_SPI_SetFIFOThreshold(SPI1, LL_SPI_FIFO_THRESHOLD_1_DATA);
    LL_SPI_SetTransferSize(SPI1, bytes);
    LL_SPI_ClearFlag_EOT(SPI1);
    LL_SPI_ClearFlag_TXTF(SPI1);
    spi_dma_active = true;
    if (HAL_DMA_StartDirectXfer_IT_Opt(&hdma_spi1_tx, (uint32_t)pixels, (uint32_t)&SPI1->TXDR,
                                       bytes, HAL_DMA_OPT_IT_NONE) == HAL_OK)
    {
      LL_SPI_EnableDMAReq_TX(SPI1);
      LL_SPI_EnableIT_EOT(SPI1);
      LL_SPI_Enable(SPI1);
      LL_SPI_StartMasterTransfer(SPI1);
      return true;
    }
    spi_dma_active = false;
    dma_failed = true;
    dma_ready = false;
  }

  /* Fallback synchronous path if DMA unavailable */
  hal_spi_handle_t *spi = mx_spi1_gethandle();
  const hal_spi_fifo_threshold_t threshold = (uintptr_t)pixels % sizeof(uint32_t) == 0U
      ? HAL_SPI_FIFO_THRESHOLD_4_DATA : HAL_SPI_FIFO_THRESHOLD_1_DATA;
  if (HAL_SPI_SetFifoThreshold(spi, threshold) != HAL_OK
      || HAL_SPI_Transmit(spi, pixels, bytes, TFT_SPI_TIMEOUT_MS) != HAL_OK
      || HAL_SPI_SetFifoThreshold(spi, HAL_SPI_FIFO_THRESHOLD_1_DATA) != HAL_OK)
  {
    ui_bus_fallback = true;
    (void)tft_error();
    return false;
  }
  return true;
}

bool tft_write_rgb565(uint16_t x, uint16_t y, uint16_t width, uint16_t height, const uint8_t *pixels)
{
  tft_dma_wait();
  if (!tft_write_rgb565_async(x, y, width, height, pixels)) return false;
  tft_dma_wait();
  return true;
}

bool tft_test_request(void)
{
  if (phase != TFT_IDLE || !tft_use_default_bus())
  {
    return false;
  }

  row = 0U;
  draw_after_setup = true;
  phase = panel_on ? TFT_DRAW : TFT_ASSERT_RESET;
  return true;
}

/**
 * @brief  查询驱动是否空闲
 * @return true: 空闲，可以开始其他占用 SPI1 的操作
 */
bool tft_test_idle(void)
{
  return phase == TFT_IDLE;
}

/**
 * @brief  作废已初始化的面板状态
 * @note   探测流程会改写 MADCTL 和反显位，调用后下一次请求将整表重新初始化。
 */
void tft_test_invalidate(void)
{
  panel_on = false;
}

/* The 1.14-inch panel needs SCK high through reset release to accept Sleep Out. */
static bool tft_set_reset_clock(bool during_reset)
{
  const hal_gpio_config_t config = {
    .mode = during_reset ? HAL_GPIO_MODE_OUTPUT : HAL_GPIO_MODE_ALTERNATE,
    .output_type = HAL_GPIO_OUTPUT_PUSHPULL,
    .pull = HAL_GPIO_PULL_NO,
    .speed = HAL_GPIO_SPEED_FREQ_HIGH,
    .alternate = HAL_GPIO_AF5_SPI1_SCK,
    .init_state = HAL_GPIO_PIN_SET,
  };
  if (!during_reset)
  {
    HAL_GPIO_WritePin(HAL_GPIOA, HAL_GPIO_PIN_5, HAL_GPIO_PIN_RESET);
  }
  return HAL_GPIO_Init(HAL_GPIOA, HAL_GPIO_PIN_5, &config) == HAL_OK;
}

const char *tft_test_poll(void)
{
  const uint32_t now = HAL_GetTick();
  switch (phase)
  {
    case TFT_IDLE:
      return NULL;
    case TFT_ASSERT_RESET:
    {
      HAL_GPIO_WritePin(TFT_RST_PORT, TFT_RST_PIN, HAL_GPIO_PIN_RESET);
      if (spi_needs_reinit)
      {
        /* The HAL can report an end-of-transfer timeout with SPI1 still enabled. */
        mx_spi1_deinit();
        if (mx_spi1_init() == NULL)
        {
          return tft_error();
        }
        spi_needs_reinit = false;
      }
      if (!tft_set_reset_clock(true))
      {
        return tft_error();
      }
      phase_at = HAL_GetTick();
      phase = TFT_RELEASE_RESET;
      return NULL;
    }
    case TFT_RELEASE_RESET:
      if (now - phase_at >= TFT_RESET_PULSE_MS)
      {
        HAL_GPIO_WritePin(TFT_RST_PORT, TFT_RST_PIN, HAL_GPIO_PIN_SET);
        phase_at = HAL_GetTick();
        phase = TFT_EXIT_SLEEP;
      }
      return NULL;
    case TFT_EXIT_SLEEP:
      if (now - phase_at >= TFT_RESET_WAIT_MS)
      {
        if (!tft_set_reset_clock(false) || !tft_command(ST7789_SLPOUT, NULL, 0U))
        {
          return tft_error();
        }
        phase_at = HAL_GetTick();
        phase = TFT_CONFIGURE;
      }
      return NULL;
    case TFT_CONFIGURE:
      if (now - phase_at >= TFT_SLEEP_OUT_WAIT_MS)
      {
        for (size_t i = 0U; i < sizeof(panel_setup) / sizeof(panel_setup[0]); ++i)
        {
          if (!tft_command(panel_setup[i].command, panel_setup[i].data, panel_setup[i].count))
          {
            return tft_error();
          }
        }
        if (!draw_after_setup)
        {
          panel_on = true;
          phase = TFT_IDLE;
          return "TFT: panel ready";
        }
        phase = TFT_DRAW;
      }
      return NULL;
    case TFT_DRAW:
      if (row == 0U && !tft_begin_frame())
      {
        return tft_error();
      }
      tft_fill_row();
      if (HAL_SPI_Transmit(mx_spi1_gethandle(), row_pixels, sizeof(row_pixels), TFT_SPI_TIMEOUT_MS) != HAL_OK)
      {
        return tft_error();
      }
      ++row;
      if (row < TFT_HEIGHT)
      {
        return NULL;
      }

      panel_on = true;
      phase = TFT_IDLE;
      pattern_sent_flag = true;
      const char *result = frame_messages[pattern];
      pattern = (pattern + 1U) % (sizeof(frame_messages) / sizeof(frame_messages[0]));
      return result;
  }
  return NULL;
}
