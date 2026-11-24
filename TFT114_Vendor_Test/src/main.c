#include "stm32c5xx.h"

#include <stddef.h>
#include <stdint.h>

enum
{
  LCD_RESET = 1U << 3,
  LCD_SDA = 1U << 4,
  LCD_SCL = 1U << 5,
  LCD_DC = 1U << 6,
  LCD_WIDTH = 135,
  LCD_HEIGHT = 240,
  UART_BAUD = 115200,
  COLOR_HOLD_MS = 1500,
};

typedef struct
{
  uint8_t command;
  uint8_t length;
  uint8_t data[14];
} lcd_setting_t;

/* GMT114-02 module example, TFT_init(). */
static const lcd_setting_t lcd_setup[] = {
  {0x3A, 1, {0x05}},
  {0xC5, 1, {0x1A}},
  {0x36, 1, {0x00}},
  {0xB2, 5, {0x05, 0x05, 0x00, 0x33, 0x33}},
  {0xB7, 1, {0x05}},
  {0xBB, 1, {0x3F}},
  {0xC0, 1, {0x2C}},
  {0xC2, 1, {0x01}},
  {0xC3, 1, {0x0F}},
  {0xC4, 1, {0x20}},
  {0xC6, 1, {0x01}},
  {0xD0, 2, {0xA4, 0xA1}},
  {0xE8, 1, {0x03}},
  {0xE9, 3, {0x09, 0x09, 0x08}},
  {0xE0, 14, {0xD0, 0x05, 0x09, 0x09, 0x08, 0x14, 0x28, 0x33,
              0x3F, 0x07, 0x13, 0x14, 0x28, 0x30}},
  {0xE1, 14, {0xD0, 0x05, 0x09, 0x09, 0x08, 0x03, 0x24, 0x32,
              0x32, 0x3B, 0x14, 0x13, 0x28, 0x2F}},
  {0x20, 0, {0}},
  {0x29, 0, {0}},
};

static const struct
{
  uint16_t rgb565;
  const char *message;
} colors[] = {
  {0xF800, "TFT114: red frame sent\r\n"},
  {0x07E0, "TFT114: green frame sent\r\n"},
  {0x001F, "TFT114: blue frame sent\r\n"},
  {0xFFFF, "TFT114: white frame sent\r\n"},
};

static volatile uint32_t milliseconds;
static uint32_t spi_half_period_cycles;
volatile uint32_t tft114_frames_sent;

void SysTick_Handler(void)
{
  ++milliseconds;
}

static void delay_ms(uint32_t duration)
{
  const uint32_t start = milliseconds;
  while (milliseconds - start <= duration)
  {
    __WFI();
  }
}

static void spi_half_period(void)
{
  const uint32_t start = DWT->CYCCNT;
  while (DWT->CYCCNT - start < spi_half_period_cycles)
  {
  }
}

static void console_init(void)
{
  RCC->APB1LENR |= RCC_APB1LENR_USART2EN;
  (void)RCC->APB1LENR;
  RCC->CCIPR1 &= ~RCC_CCIPR1_USART2SEL;
  GPIOA->AFR[1] = (GPIOA->AFR[1] & ~(0xFU << 12U)) | (4U << 12U);
  GPIOA->MODER = (GPIOA->MODER & ~(3U << 22U)) | (2U << 22U);
  const uint32_t apb_div = (RCC->CFGR2 & RCC_CFGR2_PPRE1) >> RCC_CFGR2_PPRE1_Pos;
  const uint32_t pclk1 = SystemCoreClock >> APBPrescTable[apb_div];
  USART2->BRR = (pclk1 + UART_BAUD / 2U) / UART_BAUD;
  USART2->CR1 = USART_CR1_TE | USART_CR1_UE;
}

static void console_write(const char *message)
{
  while (*message != '\0')
  {
    const uint32_t start = milliseconds;
    while ((USART2->ISR & USART_ISR_TXE_TXFNF) == 0U)
    {
      if (milliseconds - start >= 10U)
      {
        return;
      }
    }
    USART2->TDR = (uint8_t)*message++;
  }
}

static void lcd_gpio_init(void)
{
  const uint32_t lcd_pins = LCD_RESET | LCD_SDA | LCD_SCL | LCD_DC;
  const uint32_t mode_mask = 0xFFU << 6U;
  GPIOA->BSRR = LCD_SCL | ((LCD_RESET | LCD_SDA | LCD_DC) << 16U);
  GPIOA->OTYPER &= ~lcd_pins;
  GPIOA->OSPEEDR = (GPIOA->OSPEEDR & ~mode_mask) | (0x55U << 6U);
  GPIOA->PUPDR &= ~mode_mask;
  GPIOA->MODER = (GPIOA->MODER & ~mode_mask) | (0x55U << 6U);
}

static void lcd_write_byte(uint8_t byte)
{
  for (uint32_t bit = 0x80U; bit != 0U; bit >>= 1U)
  {
    GPIOA->BSRR = (byte & bit) != 0U ? LCD_SDA : (LCD_SDA << 16U);
    spi_half_period();
    GPIOA->BSRR = LCD_SCL;
    spi_half_period();
    GPIOA->BSRR = LCD_SCL << 16U;
  }
}

static void lcd_write_command(uint8_t command, const uint8_t *data, size_t length)
{
  GPIOA->BSRR = LCD_DC << 16U;
  lcd_write_byte(command);
  GPIOA->BSRR = LCD_DC;
  for (size_t i = 0; i < length; ++i)
  {
    lcd_write_byte(data[i]);
  }
}

static void lcd_init(void)
{
  lcd_gpio_init();
  delay_ms(100U);
  GPIOA->BSRR = LCD_RESET;
  delay_ms(100U);
  GPIOA->BSRR = LCD_SCL << 16U;
  lcd_write_command(0x11, NULL, 0);
  delay_ms(120U);

  for (size_t i = 0; i < sizeof(lcd_setup) / sizeof(lcd_setup[0]); ++i)
  {
    lcd_write_command(lcd_setup[i].command, lcd_setup[i].data, lcd_setup[i].length);
  }
}

static void lcd_fill(uint16_t color)
{
  const uint8_t columns[] = {0x00, 0x34, 0x00, 0xBA};
  const uint8_t rows[] = {0x00, 0x28, 0x01, 0x17};
  lcd_write_command(0x2A, columns, sizeof(columns));
  lcd_write_command(0x2B, rows, sizeof(rows));
  lcd_write_command(0x2C, NULL, 0);
  for (uint32_t pixel = 0; pixel < LCD_WIDTH * LCD_HEIGHT; ++pixel)
  {
    lcd_write_byte((uint8_t)(color >> 8U));
    lcd_write_byte((uint8_t)color);
  }
  ++tft114_frames_sent;
}

int main(void)
{
  SystemCoreClockUpdate();
  RCC->AHB2ENR |= RCC_AHB2ENR_GPIOAEN;
  (void)RCC->AHB2ENR;
  SysTick_Config(SystemCoreClock / 1000U);
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  spi_half_period_cycles = (SystemCoreClock + 1999999U) / 2000000U;

  console_init();
  console_write("\r\nTFT114: vendor sequence, GPIO SPI\r\n");
  lcd_init();

  for (;;)
  {
    for (size_t i = 0; i < sizeof(colors) / sizeof(colors[0]); ++i)
    {
      lcd_fill(colors[i].rgb565);
      console_write(colors[i].message);
      delay_ms(COLOR_HOLD_MS);
    }
  }
}
