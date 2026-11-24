/**
  ******************************************************************************
  * file           : main.c
  * brief          : Board bring-up demo for the STM32C542CCU6 core board.
  ******************************************************************************
  *
  * Copyright (c) 2025 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "stm32c5xx_ll_tim.h"
#include "tft_test.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum
{
  HEARTBEAT_INTERVAL_MS = 500,
  BUTTON_DEBOUNCE_MS = 20,
  BUZZER_DURATION_MS = 80,
  BUZZER_FREQUENCY_HZ = 4000,
  TEST_PWM_FREQUENCY_HZ = 1000,
  PWM_COUNTER_HZ = 1000000,
  IO_TIMEOUT_MS = 20,
  RGB_BRIGHTNESS = 24,
  RGB_COLOR_COUNT = 4,
  ENCODER_EDGES_PER_CYCLE = 4
};

typedef struct
{
  uint32_t changed_at;
  bool raw_pressed;
  bool stable_pressed;
} button_t;

static void console_write(const char *message)
{
  (void)HAL_UART_Transmit(mx_usart2_uart_gethandle(), message,
                         (uint32_t)strlen(message), IO_TIMEOUT_MS);
}

static void console_help(void)
{
  console_write("Commands: h help, f flash ID, b buzzer, r next RGB,\r\n"
                "          a ADC sample, p PWM on/off, t TFT pattern\r\n");
}

static void flash_test(void)
{
  const uint8_t command[] = {0x9FU, 0U, 0U, 0U};
  uint8_t response[sizeof(command)];

  HAL_GPIO_WritePin(SPI2_CS_PORT, SPI2_CS_PIN, SPI2_CS_ACTIVE_STATE);
  const hal_status_t status = HAL_SPI_TransmitReceive(mx_spi2_gethandle(), command,
                                                     response, sizeof(command), IO_TIMEOUT_MS);
  HAL_GPIO_WritePin(SPI2_CS_PORT, SPI2_CS_PIN, SPI2_CS_INACTIVE_STATE);

  if (status != HAL_OK)
  {
    console_write("Flash: SPI transfer failed\r\n");
    return;
  }

  const bool matches = response[1] == 0xC8U && response[2] == 0x40U && response[3] == 0x18U;
  char message[80];
  (void)snprintf(message, sizeof(message), "Flash JEDEC %02X %02X %02X: %s\r\n",
                 (unsigned int)response[1], (unsigned int)response[2], (unsigned int)response[3],
                 matches ? "PASS (GD25Q128E)" : "FAIL (expected C8 40 18)");
  console_write(message);
}

static bool adc_init(void)
{
  hal_adc_handle_t *adc = mx_adc1_gethandle();
  const hal_adc_channel_config_t channel = {
    .group = HAL_ADC_GROUP_REGULAR,
    .sequencer_rank = 1,
    .sampling_time = HAL_ADC_SAMPLING_TIME_139CYCLES,
    .input_mode = HAL_ADC_IN_SINGLE_ENDED
  };

  return HAL_RCC_ADCDAC_SetKernelClkPrescaler(HAL_RCC_ADCDAC_PRESCALER4) == HAL_OK
         && HAL_ADC_SetConfigChannel(adc, HAL_ADC_CHANNEL_2, &channel) == HAL_OK
         && HAL_ADC_Start(adc) == HAL_OK
         && HAL_ADC_Calibrate(adc) == HAL_OK;
}

static void adc_test(bool ready)
{
  hal_adc_handle_t *adc = mx_adc1_gethandle();
  if (!ready || HAL_ADC_REG_StartConv(adc) != HAL_OK)
  {
    console_write("ADC PA2: unavailable\r\n");
    return;
  }

  if (HAL_ADC_REG_PollForConv(adc, IO_TIMEOUT_MS) != HAL_OK)
  {
    (void)HAL_ADC_REG_StopConv(adc);
    console_write("ADC PA2: conversion timed out\r\n");
    return;
  }

  const uint32_t sample = (uint32_t)HAL_ADC_REG_ReadConversionData(adc);
  const uint32_t millivolts = (sample * 3300U + 2047U) / 4095U;
  char message[64];
  (void)snprintf(message, sizeof(message), "ADC PA2: %lu/4095, approx. %lu mV\r\n",
                 (unsigned long)sample, (unsigned long)millivolts);
  console_write(message);
}

static bool pwm_init(TIM_TypeDef *timer, uint32_t frequency, hal_gpio_t port,
                     uint32_t pin, hal_gpio_af_t alternate)
{
  const uint32_t timer_clock = HAL_RCC_TIM_GetKernelClkFreq(timer);
  if (timer_clock < PWM_COUNTER_HZ)
  {
    return false;
  }

  LL_TIM_SetPrescaler(timer, timer_clock / PWM_COUNTER_HZ - 1U);
  LL_TIM_SetAutoReload(timer, PWM_COUNTER_HZ / frequency - 1U);
  LL_TIM_OC_SetMode(timer, LL_TIM_CHANNEL_CH2, LL_TIM_OCMODE_PWM1);
  LL_TIM_OC_EnablePreload(timer, LL_TIM_CHANNEL_CH2);
  LL_TIM_OC_SetCompareCH2(timer, 0U);
  LL_TIM_GenerateEvent_UPDATE(timer);
  LL_TIM_CC_EnableChannel(timer, LL_TIM_CHANNEL_CH2);
  LL_TIM_EnableCounter(timer);

  const hal_gpio_config_t config = {
    .mode = HAL_GPIO_MODE_ALTERNATE,
    .output_type = HAL_GPIO_OUTPUT_PUSHPULL,
    .pull = HAL_GPIO_PULL_NO,
    .speed = HAL_GPIO_SPEED_FREQ_LOW,
    .alternate = alternate
  };
  return HAL_GPIO_Init(port, pin, &config) == HAL_OK;
}

static bool button_pressed(button_t *button, bool raw_pressed, uint32_t now)
{
  if (raw_pressed != button->raw_pressed)
  {
    button->raw_pressed = raw_pressed;
    button->changed_at = now;
  }
  if (button->stable_pressed != raw_pressed && now - button->changed_at >= BUTTON_DEBOUNCE_MS)
  {
    button->stable_pressed = raw_pressed;
    return raw_pressed;
  }
  return false;
}

static uint8_t encoder_read(void)
{
  const uint8_t phase_a = HAL_GPIO_ReadPin(A_PORT, A_PIN) == HAL_GPIO_PIN_SET;
  const uint8_t phase_b = HAL_GPIO_ReadPin(B_PORT, B_PIN) == HAL_GPIO_PIN_SET;
  return (uint8_t)((phase_a << 1U) | phase_b);
}

static bool rgb_init(void)
{
  DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  const uint32_t start = DWT->CYCCNT;
  __NOP();
  __NOP();
  return DWT->CYCCNT != start;
}

/* The GPIO edge timing must also hold in the otherwise unoptimized debug build. */
__attribute__((optimize("O2")))
static void rgb_send(uint32_t grb)
{
  /* Use 350 and 950 ns pulses in a 1.30 us slot for the XL-1615. */
  const uint32_t cycles_per_us = SystemCoreClock / 1000000U;
  const uint32_t bit_cycles = cycles_per_us * 130U / 100U;
  const uint32_t zero_cycles = cycles_per_us * 35U / 100U;
  const uint32_t one_cycles = cycles_per_us * 95U / 100U;

  /* DIN stays low for at least the 200 us latch interval between frames. */
  HAL_Delay(1U);
  const uint32_t primask = __get_PRIMASK();
  __disable_irq();
  uint32_t edge = DWT->CYCCNT;
  for (uint32_t mask = 1U << 23U; mask != 0U; mask >>= 1U)
  {
    const uint32_t high_cycles = (grb & mask) != 0U ? one_cycles : zero_cycles;
    while ((uint32_t)(DWT->CYCCNT - edge) < bit_cycles) {}
    edge = DWT->CYCCNT;
    GPIOE->BSRR = LED_RGB_PIN;
    while ((uint32_t)(DWT->CYCCNT - edge) < high_cycles) {}
    GPIOE->BSRR = (uint32_t)LED_RGB_PIN << 16U;
  }
  __set_PRIMASK(primask);
}

static void rgb_show(uint8_t index, bool ready)
{
  static const uint32_t colors[RGB_COLOR_COUNT] = {
    RGB_BRIGHTNESS << 8U, RGB_BRIGHTNESS << 16U, RGB_BRIGHTNESS, 0U
  };
  static const char *const names[RGB_COLOR_COUNT] = {
    "RGB: red\r\n", "RGB: green\r\n", "RGB: blue\r\n", "RGB: off\r\n"
  };
  if (ready)
  {
    rgb_send(colors[index]);
    console_write(names[index]);
  }
  else
  {
    console_write("RGB: DWT cycle counter unavailable\r\n");
  }
}

int main(void)
{
  if (mx_system_init() != SYSTEM_OK)
  {
    return -1;
  }

  HAL_RCC_TIM2_EnableClock();
  HAL_RCC_TIM12_EnableClock();
  const bool buzzer_ready = pwm_init(TIM2, BUZZER_FREQUENCY_HZ, BUZZER_PORT, BUZZER_PIN,
                                    HAL_GPIO_AF1_TIM2_CH2);
  const bool pwm_ready = pwm_init(TIM12, TEST_PWM_FREQUENCY_HZ, PWM_PORT, PWM_PIN,
                                 HAL_GPIO_AF2_TIM12_CH2);
  const bool adc_ready = adc_init();
  const bool rgb_ready = rgb_init();

  console_write("\r\nSTM32C542CCU6 board test | USART2 115200 8N1\r\n");
  flash_test();
  console_help();

  uint8_t color = 0U;
  rgb_show(color, rgb_ready);
  uint32_t heartbeat_at = HAL_GetTick();
  uint32_t buzzer_at = 0U;
  bool buzzer_on = false;
  bool pwm_on = false;
  button_t user_button = {0};
  button_t encoder_button = {0};
  uint8_t phase = encoder_read();
  int8_t encoder_edges = 0;
  static const int8_t encoder_step[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};

  HAL_GPIO_WritePin(LED_PORT, LED_PIN, LED_ACTIVE_STATE);
  while (true)
  {
    const uint32_t now = HAL_GetTick();
    if (now - heartbeat_at >= HEARTBEAT_INTERVAL_MS)
    {
      heartbeat_at = now;
      HAL_GPIO_TogglePin(LED_PORT, LED_PIN);
    }
    if (buzzer_on && now - buzzer_at >= BUZZER_DURATION_MS)
    {
      LL_TIM_OC_SetCompareCH2(TIM2, 0U);
      buzzer_on = false;
    }

    const bool user_press = button_pressed(&user_button,
        HAL_GPIO_ReadPin(USER_KEY_PORT, USER_KEY_PIN) == HAL_GPIO_PIN_RESET, now);
    const bool encoder_press = button_pressed(&encoder_button,
        HAL_GPIO_ReadPin(S_PORT, S_PIN) == HAL_GPIO_PIN_RESET, now);
    uint8_t command = 0U;
    (void)HAL_UART_Receive(mx_usart2_uart_gethandle(), &command, 1U, 0U);

    if (user_press || command == 'b')
    {
      if (buzzer_ready)
      {
        LL_TIM_OC_SetCompareCH2(TIM2, PWM_COUNTER_HZ / BUZZER_FREQUENCY_HZ / 2U);
        buzzer_at = HAL_GetTick();
        buzzer_on = true;
        console_write(user_press ? "USER_KEY: pressed, buzzer on\r\n" : "Buzzer: 4 kHz\r\n");
      }
      else
      {
        console_write("Buzzer: timer unavailable\r\n");
      }
    }

    const uint8_t next_phase = encoder_read();
    if ((phase ^ next_phase) == 3U)
    {
      encoder_edges = 0;
    }
    else
    {
      encoder_edges += encoder_step[(phase << 2U) | next_phase];
    }
    phase = next_phase;

    if (encoder_press || command == 'r' || encoder_edges >= ENCODER_EDGES_PER_CYCLE)
    {
      color = (uint8_t)((color + 1U) % RGB_COLOR_COUNT);
      encoder_edges = 0;
      rgb_show(color, rgb_ready);
    }
    else if (encoder_edges <= -ENCODER_EDGES_PER_CYCLE)
    {
      color = (uint8_t)((color + RGB_COLOR_COUNT - 1U) % RGB_COLOR_COUNT);
      encoder_edges = 0;
      rgb_show(color, rgb_ready);
    }

    switch (command)
    {
      case 'h':
      case '?':
        console_help();
        break;
      case 'f':
        flash_test();
        break;
      case 'a':
        adc_test(adc_ready);
        break;
      case 't':
        if (!tft_test_request())
        {
          console_write("TFT: refresh in progress\r\n");
        }
        break;
      case 'p':
        if (pwm_ready)
        {
          pwm_on = !pwm_on;
          LL_TIM_OC_SetCompareCH2(TIM12, pwm_on ? PWM_COUNTER_HZ / TEST_PWM_FREQUENCY_HZ / 2U : 0U);
          console_write(pwm_on ? "PWM PC15: 1 kHz, 50%\r\n" : "PWM PC15: off\r\n");
        }
        else
        {
          console_write("PWM PC15: timer unavailable\r\n");
        }
        break;
      default:
        break;
    }

    const char *tft_message = tft_test_poll();
    if (tft_message != NULL)
    {
      console_write(tft_message);
    }
  }
}
