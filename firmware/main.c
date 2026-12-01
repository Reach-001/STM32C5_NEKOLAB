/**
  ******************************************************************************
  * file           : main.c
  * brief          : Cooperative bare-metal firmware for STM32C542CCU6 core board.
  ******************************************************************************
  */
#include "main.h"
#include "console.h"
#include "device.h"
#include "identity.h"
#include "scheduler.h"
#include "stm32c5xx_ll_dbgmcu.h"
#include "stm32c5xx_ll_exti.h"
#include "stm32c5xx_ll_iwdg.h"
#include "tft_test.h"
#include "uart_debug.h"
#include "ui.h"

enum {
  HEARTBEAT_MS = 500,
  INPUT_POLL_MS = 5,
  DEBOUNCE_MS = 20,
  LONG_PRESS_MS = 550,
  PATTERN_HOLD_MS = 1250,
  ENCODER_STEP_MS = 20,
  ENCODER_BACKLOG_MAX = 10,
  IWDG_RELOAD_VALUE = 1500, /* ~3 s at 32 kHz LSI / 64 prescaler */
};

typedef enum
{
  DISP_OWNER_UI = 0,
  DISP_OWNER_PATTERN,
} disp_owner_t;

typedef struct
{
  uint32_t changed_at;
  uint32_t pressed_at;
  bool raw, down, long_fired;
} button_t;

static uint8_t encoder_last_phase;
static int8_t encoder_edges;
static volatile int8_t encoder_pending;
static uint32_t encoder_nav_at;

static button_t back_button;
static button_t encoder_button;
static disp_owner_t disp_owner = DISP_OWNER_UI;
static uint32_t pattern_hold_at;

static void encoder_discard(void)
{
  const uint32_t irq_state = __get_PRIMASK();
  __disable_irq();
  encoder_pending = 0;
  encoder_edges = 0;
  __set_PRIMASK(irq_state);
}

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
      button->long_fired = false;
      encoder_discard();
      if (!back_key)
      {
        /* Dial press triggers Enter immediately for snappy response. */
        (void)ui_post_event(UI_ENTER);
      }
    }
    else if (back_key && !button->long_fired)
    {
      /* USER short press triggers Back cleanly on release. */
      encoder_discard();
      (void)ui_post_event(UI_BACK);
    }
  }
  else if (back_key && button->down && !button->long_fired && now - button->pressed_at >= LONG_PRESS_MS)
  {
    /* USER long press jumps directly to Home (or Standby from root). */
    button->long_fired = true;
    encoder_discard();
    (void)ui_post_event(UI_HOME);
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

static void iwdg_init(void)
{
  /* Keep SWD debug active during __WFI() Sleep and pause IWDG when halted. */
  LL_DBGMCU_EnableDebugLowPowerMode(LL_DBGMCU_SLEEP_MODE_DEBUG);
  LL_DBGMCU_APB1_GRP1_FreezePeriph(LL_DBGMCU_IWDG_STOP);
  LL_IWDG_Enable(IWDG);
  LL_IWDG_EnableWriteAccess(IWDG);
  LL_IWDG_SetPrescaler(IWDG, LL_IWDG_PRESCALER_64);
  LL_IWDG_SetReloadCounter(IWDG, IWDG_RELOAD_VALUE);
  const uint32_t start = HAL_GetTick();
  while (LL_IWDG_IsReady(IWDG) == 0U && HAL_GetTick() - start < 50U) {}
  LL_IWDG_ReloadCounter(IWDG);
}

/* ---------- Cooperative Bare-Metal Tasks ---------- */

static void task_heartbeat(uint32_t now)
{
  (void)now;
  HAL_GPIO_TogglePin(LED_PORT, LED_PIN);
}

static void task_input(uint32_t now)
{
  poll_button(&back_button, HAL_GPIO_ReadPin(USER_KEY_PORT, USER_KEY_PIN) == HAL_GPIO_PIN_RESET, now, true);
  poll_button(&encoder_button, HAL_GPIO_ReadPin(S_PORT, S_PIN) == HAL_GPIO_PIN_RESET, now, false);

  if (encoder_pending != 0 && now - encoder_nav_at >= ENCODER_STEP_MS)
  {
    const uint32_t irq_state = __get_PRIMASK();
    __disable_irq();
    const int8_t pending = encoder_pending;
    const int8_t detent = pending > 0 ? 1 : (pending < 0 ? -1 : 0);
    encoder_pending = pending - detent;
    __set_PRIMASK(irq_state);
    if (detent != 0)
    {
      encoder_nav_at = now;
      (void)ui_post_event(detent > 0 ? UI_NEXT : UI_PREVIOUS);
    }
  }
}

static void task_console(uint32_t now)
{
  (void)now;
  console_poll();
}

static void task_uart_debug(uint32_t now)
{
  (void)now;
  uart_debug_poll();
}

static void task_device(uint32_t now)
{
  device_poll(now);
}

static void task_display(uint32_t now)
{
  const char *message = tft_test_poll();
  if (message != NULL)
  {
    console_report(message);
  }
  if (tft_test_take_pattern_sent())
  {
    disp_owner = DISP_OWNER_PATTERN;
    pattern_hold_at = now;
  }

  /* Explicit display bus ownership arbiter */
  if (disp_owner == DISP_OWNER_PATTERN)
  {
    if (now - pattern_hold_at >= PATTERN_HOLD_MS)
      disp_owner = DISP_OWNER_UI;
  }
  else
  {
    disp_owner = DISP_OWNER_UI;
  }

  tft_test_prepare();
  ui_poll(now, disp_owner == DISP_OWNER_UI && tft_test_ready());
}

static bool system_can_sleep(void)
{
  return encoder_pending == 0
         && !console_busy()
         && !ui_is_busy()
         && !tft_test_needs_cpu();
}

int main(void)
{
  if (mx_system_init() != SYSTEM_OK)
  {
    return -1;
  }

  sched_init();
  identity_init();
  device_init();
  (void)console_init();
  ui_init();
  encoder_init();
  tft_test_prepare();
  iwdg_init();

  (void)sched_add("heartbeat", task_heartbeat, HEARTBEAT_MS);
  (void)sched_add("input", task_input, INPUT_POLL_MS);
  (void)sched_add("console", task_console, 0U);
  (void)sched_add("uart_dbg", task_uart_debug, 0U);
  (void)sched_add("device", task_device, 0U);
  (void)sched_add("display", task_display, 0U);

  HAL_GPIO_WritePin(LED_PORT, LED_PIN, LED_ACTIVE_STATE);
  for (;;)
  {
    sched_tick(HAL_GetTick());
    LL_IWDG_ReloadCounter(IWDG);
    __disable_irq();
    if (system_can_sleep())
    {
      __DSB();
      __WFI();
    }
    __enable_irq();
  }
}
