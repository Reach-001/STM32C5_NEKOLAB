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
#include "main.h"
#include "console.h"
#include "device.h"
#include "stm32c5xx_ll_exti.h"
#include "tft_measure.h"
#include "tft_probe.h"
#include "tft_test.h"
#include "ui.h"
#include "uart_debug.h"

#include <string.h>

enum {
  HEARTBEAT_MS = 500, DEBOUNCE_MS = 20, LONG_PRESS_MS = 550, PATTERN_HOLD_MS = 1250,
  ENCODER_STEP_MS = 50, ENCODER_BACKLOG_MAX = 4,
};

static uint8_t encoder_last_phase;
static int8_t encoder_edges;
static volatile int8_t encoder_pending;
static uint32_t encoder_nav_at;

static void encoder_discard(void)
{
  const uint32_t irq_state = __get_PRIMASK();
  __disable_irq();
  encoder_pending = 0;
  encoder_edges = 0;
  __set_PRIMASK(irq_state);
}

typedef struct
{
  uint32_t changed_at;
  uint32_t pressed_at;
  bool raw, down, held;
} button_t;

static void poll_button(button_t *button, bool raw, uint32_t now, bool back_key)
{
  if (button->raw != raw)
  {
    button->raw = raw;
    button->changed_at = now;
  }
  if (button->down != raw && now - button->changed_at >= DEBOUNCE_MS)
  {
    button->down = raw;
    if (raw)
    {
      button->pressed_at = now;
      button->held = false;
      encoder_discard();
      if (back_key)
      {
        ui_input(UI_BACK);
      }
    }
    else if (!back_key && !button->held)
    {
      encoder_discard();
      ui_input(UI_ENTER);
    }
  }
  if (!back_key && button->down && raw && !button->held && now - button->pressed_at >= LONG_PRESS_MS)
  {
    button->held = true;
    encoder_discard();
    ui_input(UI_BACK);
  }
}

static uint8_t encoder_phase(void)
{
  const uint8_t a = (GPIOB->IDR & A_PIN) != 0U;
  const uint8_t b = (GPIOA->IDR & B_PIN) != 0U;
  return (uint8_t)((a << 1U) | b);
}

static void encoder_edge(uint32_t line)
{
  static const int8_t direction[16] = {0, 1, -1, 0, -1, 0, 0, 1, 1, 0, 0, -1, 0, -1, 1, 0};
  LL_EXTI_ClearRisingFlag_0_31(line);
  LL_EXTI_ClearFallingFlag_0_31(line);

  const uint8_t phase = encoder_phase();
  const uint8_t before = encoder_last_phase;
  encoder_last_phase = phase;
  if ((phase ^ before) == 3U)
  {
    encoder_edges = 0;
    return;
  }

  encoder_edges += direction[(before << 2U) | phase];
  if (encoder_edges == 4 || encoder_edges == -4)
  {
    const int8_t detent = encoder_edges > 0 ? 1 : -1;
    encoder_edges = 0;
    int8_t pending = encoder_pending;
    // Reversing direction replaces motion that has not been shown yet.
    if ((detent > 0 && pending < 0) || (detent < 0 && pending > 0))
    {
      pending = 0;
    }
    if (pending + detent <= ENCODER_BACKLOG_MAX && pending + detent >= -ENCODER_BACKLOG_MAX)
    {
      encoder_pending = pending + detent;
    }
  }
}

void EXTI8_IRQHandler(void)
{
  encoder_edge(LL_EXTI_LINE_8);
}

void EXTI14_IRQHandler(void)
{
  encoder_edge(LL_EXTI_LINE_14);
}

static void encoder_init(void)
{
  const uint32_t lines = LL_EXTI_LINE_8 | LL_EXTI_LINE_14;
  LL_EXTI_SetEXTISource(LL_EXTI_GPIO_PORTA, LL_EXTI_GPIO_LINE8);
  LL_EXTI_SetEXTISource(LL_EXTI_GPIO_PORTB, LL_EXTI_GPIO_LINE14);
  LL_EXTI_EnableRisingTrig_0_31(lines);
  LL_EXTI_EnableFallingTrig_0_31(lines);
  LL_EXTI_ClearRisingFlag_0_31(lines);
  LL_EXTI_ClearFallingFlag_0_31(lines);
  encoder_last_phase = encoder_phase();
  encoder_nav_at = HAL_GetTick() - ENCODER_STEP_MS;

  NVIC_SetPriority(EXTI8_IRQn, 5U);
  NVIC_SetPriority(EXTI14_IRQn, 5U);
  NVIC_EnableIRQ(EXTI8_IRQn);
  NVIC_EnableIRQ(EXTI14_IRQn);
  LL_EXTI_EnableIT_0_31(lines);
}

static void poll_encoder(uint32_t now)
{
  if (encoder_pending == 0 || now - encoder_nav_at < ENCODER_STEP_MS)
  {
    return;
  }

  const uint32_t irq_state = __get_PRIMASK();
  __disable_irq();
  const int8_t pending = encoder_pending;
  const int8_t detent = pending > 0 ? 1 : (pending < 0 ? -1 : 0);
  encoder_pending = pending - detent;
  __set_PRIMASK(irq_state);
  if (detent != 0)
  {
    encoder_nav_at = now;
    ui_input(detent > 0 ? UI_NEXT : UI_PREVIOUS);
  }
}

int main(void)
{
  if (mx_system_init() != SYSTEM_OK)
  {
    return -1;
  }

  device_init();
  (void)console_init();
  ui_init();
  encoder_init();
  tft_test_prepare();

  uint32_t heartbeat_at = HAL_GetTick();
  uint32_t pattern_at = 0;
  bool hold_pattern = false;
  button_t back_button = {0}, encoder_button = {0};
  HAL_GPIO_WritePin(LED_PORT, LED_PIN, LED_ACTIVE_STATE);
  for (;;)
  {
    const uint32_t now = HAL_GetTick();
    if (now - heartbeat_at >= HEARTBEAT_MS)
    {
      heartbeat_at = now;
      HAL_GPIO_TogglePin(LED_PORT, LED_PIN);
    }
    poll_button(&back_button, HAL_GPIO_ReadPin(USER_KEY_PORT, USER_KEY_PIN) == HAL_GPIO_PIN_RESET, now, true);
    poll_button(&encoder_button, HAL_GPIO_ReadPin(S_PORT, S_PIN) == HAL_GPIO_PIN_RESET, now, false);
    poll_encoder(now);
    console_poll();
    uart_debug_poll();
    device_poll(now);

    const char *message = tft_test_poll();
    if (message != NULL)
    {
      if (strstr(message, " sent") != NULL)
      {
        pattern_at = HAL_GetTick();
        hold_pattern = true;
      }
      console_report(message);
    }
    message = tft_probe_poll();
    if (message != NULL)
    {
      console_report(message);
    }
    message = tft_measure_poll();
    if (message != NULL)
    {
      console_report(message);
    }

    const bool diagnostics_busy = tft_probe_busy() || tft_measure_busy();
    if (!diagnostics_busy)
    {
      tft_test_prepare();
    }
    if (hold_pattern && HAL_GetTick() - pattern_at >= PATTERN_HOLD_MS)
    {
      hold_pattern = false;
    }
    ui_poll(now, !diagnostics_busy && !hold_pattern && tft_test_ready());
  }
}
