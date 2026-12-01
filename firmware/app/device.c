#include "device.h"
#include "ext_flash.h"
#include "ext_font.h"
#include "main.h"
#include "settings.h"
#include "stm32c5xx_ll_adc.h"
#include "stm32c5xx_ll_tim.h"
#include "tft_test.h"
#include "uart_debug.h"

enum {
  BUZZER_DURATION_MS = 80,
  BUZZER_FREQUENCY_HZ = 4000,
  TEST_PWM_FREQUENCY_HZ = 1000,
  PWM_COUNTER_HZ = 1000000,
  RGB_COLOR_COUNT = 4,
  EVENT_COUNT = 32,
};

const device_buzzer_tone_t device_buzzer_tones[DEVICE_BUZZER_TONE_COUNT] = {
  {"Low", 2600},
  {"Mid", BUZZER_FREQUENCY_HZ},
  {"High", 5400},
  {"Do-Si", 2093},
  {"Custom", BUZZER_FREQUENCY_HZ},
};

/* C7..B7 sits cleanly inside the onboard buzzer's 2-4 kHz resonance band. */
const device_buzzer_tone_t device_buzzer_notes[DEVICE_BUZZER_NOTE_COUNT] = {
  {"Do", 2093},
  {"Re", 2349},
  {"Mi", 2637},
  {"Fa", 2794},
  {"Sol", 3136},
  {"La", 3520},
  {"Si", 3951},
};

typedef struct {
  uint16_t freq_hz;
  uint16_t duration_ms;
} melody_step_t;

/* Classic DJI Mavic / Phantom 4 startup chime (C7-D7-G7 ... D7-G7 in buzzer resonance band). */
static const melody_step_t boot_melody_dji[] = {
  {2093, 95}, {0, 18}, {2349, 95}, {0, 18}, {3136, 130}, {0, 85}, {2349, 80}, {0, 18}, {3136, 180},
};

static const melody_step_t boot_melody_triad[] = {
  {2093, 70}, {0, 15}, {2637, 70}, {0, 15}, {3136, 110},
};

static const melody_step_t boot_melody_ding[] = {
  {2093, 55}, {0, 15}, {4186, 140},
};

static const melody_step_t boot_melody_astra[] = {
  {2093, 55}, {0, 12}, {2637, 55}, {0, 12}, {3136, 55}, {0, 12}, {4186, 130},
};

static const melody_step_t boot_melody_esc[] = {
  {2093, 60}, {0, 15}, {2794, 60}, {0, 15}, {3520, 90},
};

static device_state_t state;
static device_event_t events[EVENT_COUNT];
static unsigned event_head, event_count;
static uint32_t beep_at, adc_at;
static uint16_t beep_duration_ms = BUZZER_DURATION_MS;
static bool beeping;
static const melody_step_t *melody_steps;
static unsigned melody_count, melody_index;
static uint32_t melody_step_at;
static bool settings_dirty;
static bool silent_restore;
static uint32_t settings_dirty_at;
static bool rgb_pending;
static uint32_t rgb_pending_grb;
static uint32_t rgb_last_tx_cycles;
static bool rgb_ever_sent;
static bool adc_converting;
static uint32_t adc_conv_started_at;

static void apply_pwm(void);
static void rgb_show(void);

static const uint8_t cfg_uart_ports[3] = {0U, 2U, 3U}; /* USART1, UART4, UART5 */

static uint8_t find_baud_idx(uint32_t rate)
{
  for (uint8_t i = 0; i < UART_BAUD_COUNT; ++i)
    if (uart_bauds[i] == rate) return i;
  return 4U; /* 115200 */
}

static void mark_settings_dirty(void)
{
  if (silent_restore) return;
  settings_dirty = true;
  settings_dirty_at = HAL_GetTick();
}

void device_set_silent_restore(bool silent)
{
  silent_restore = silent;
}

static void build_settings_snapshot(app_settings_t *out)
{
  out->pwm_freq_hz = state.pwm_freq_hz;
  out->buzzer_custom_hz = state.buzzer_custom_hz;
  out->pwm_on = state.pwm_on ? 1U : 0U;
  out->pwm_duty = state.pwm_duty;
  out->buzzer_tone = state.buzzer_tone;
  out->buzzer_note = state.buzzer_note;
  out->buzzer_volume = state.buzzer_volume;
  out->boot_sound = state.boot_sound;
  out->rgb_index = state.rgb_index;
  out->rgb_brightness = state.rgb_brightness;
  for (unsigned i = 0; i < 3U; ++i)
  {
    const uart_port_status_t u = uart_debug_status(cfg_uart_ports[i]);
    const uint8_t en = u.enabled ? 0x80U : 0x00U;
    const uint8_t baud = (uint8_t)((find_baud_idx(u.baud) & 0x07U) << 4U);
    const uint8_t fmt = (uint8_t)(u.format & 0x03U);
    out->uart_packed[i] = (uint8_t)(en | baud | fmt);
  }
  out->key_sound_mode = state.key_sound ? 2U : 1U;
  out->standby_mode = (uint8_t)(state.auto_standby + 1U);
  out->lang_mode = (state.language == DEVICE_LANG_EN) ? 1U : 2U;
}

static void apply_loaded_settings(const app_settings_t *in)
{
  if (in->pwm_freq_hz >= 100U && in->pwm_freq_hz <= 50000U)
    state.pwm_freq_hz = in->pwm_freq_hz;
  if (in->pwm_duty <= 100U)
    state.pwm_duty = in->pwm_duty;
  state.pwm_on = (in->pwm_on != 0U) && state.pwm_ready;

  if (in->buzzer_tone < DEVICE_BUZZER_TONE_COUNT)
    state.buzzer_tone = in->buzzer_tone;
  if (in->buzzer_note < DEVICE_BUZZER_NOTE_COUNT)
    state.buzzer_note = in->buzzer_note;
  if (in->buzzer_custom_hz >= DEVICE_BUZZER_HZ_MIN && in->buzzer_custom_hz <= DEVICE_BUZZER_HZ_MAX)
    state.buzzer_custom_hz = in->buzzer_custom_hz;
  if (in->buzzer_volume <= 100U)
    state.buzzer_volume = in->buzzer_volume;
  if (in->boot_sound < DEVICE_BOOT_SOUND_COUNT)
    state.boot_sound = in->boot_sound;

  if (in->rgb_index < RGB_COLOR_COUNT)
    state.rgb_index = in->rgb_index;
  if (in->rgb_brightness <= 100U)
    state.rgb_brightness = in->rgb_brightness;

  for (unsigned i = 0; i < 3U; ++i)
  {
    const uint8_t p = cfg_uart_ports[i];
    const uint8_t packed = in->uart_packed[i];
    const bool en = (packed & 0x80U) != 0U;
    const unsigned baud = (packed >> 4U) & 0x07U;
    const unsigned fmt = packed & 0x03U;
    if (baud < UART_BAUD_COUNT && fmt < UART_FORMAT_COUNT)
      (void)uart_debug_set_format(p, baud, fmt);
    if (en)
      (void)uart_debug_enable(p, true);
  }
  state.key_sound = (in->key_sound_mode != 1U);
  if (in->standby_mode >= 1U && in->standby_mode <= DEVICE_STANDBY_COUNT)
    state.auto_standby = (uint8_t)(in->standby_mode - 1U);
  else
    state.auto_standby = DEVICE_STANDBY_60S;
  state.language = (in->lang_mode == 1U) ? DEVICE_LANG_EN : DEVICE_LANG_ZH;
}

bool device_save_settings(void)
{
  app_settings_t snap;
  build_settings_snapshot(&snap);
  settings_dirty = false;
  return settings_save(&snap);
}

static void apply_factory_defaults(void)
{
  state.pwm_on = false;
  state.pwm_freq_hz = TEST_PWM_FREQUENCY_HZ;
  state.pwm_duty = 50U;
  state.buzzer_tone = DEVICE_BUZZER_TONE_MID;
  state.buzzer_note = 0U;
  state.buzzer_custom_hz = BUZZER_FREQUENCY_HZ;
  state.buzzer_volume = 60U;
  state.boot_sound = DEVICE_BOOT_SOUND_DJI;
  state.auto_standby = DEVICE_STANDBY_60S;
  state.language = DEVICE_LANG_ZH;
  state.key_sound = true;
  state.rgb_index = 0U;
  state.rgb_brightness = 10U;
}

bool device_reset_settings(void)
{
  settings_dirty = false;
  apply_factory_defaults();
  if (state.pwm_ready) apply_pwm();
  rgb_show();
  return settings_erase();
}

uint16_t device_settings_saved_count(void)
{
  return settings_save_count();
}

static uint16_t adc_vdda_mv = 3300U;

static bool adc_init(void)
{
  hal_adc_handle_t *adc = mx_adc1_gethandle();
  const hal_adc_channel_config_t vref_ch = {
    .group = HAL_ADC_GROUP_REGULAR,
    .sequencer_rank = 1,
    .sampling_time = HAL_ADC_SAMPLING_TIME_289CYCLES,
    .input_mode = HAL_ADC_IN_SINGLE_ENDED,
  };
  const hal_adc_channel_config_t pa2_ch = {
    .group = HAL_ADC_GROUP_REGULAR,
    .sequencer_rank = 1,
    .sampling_time = HAL_ADC_SAMPLING_TIME_289CYCLES,
    .input_mode = HAL_ADC_IN_SINGLE_ENDED,
  };
  const hal_adc_ovs_config_t ovs = {
    .scope = HAL_ADC_OVS_REG_CONTINUED,
    .discont = HAL_ADC_OVS_CONT,
    .ratio = 16U,
    .shift = 4U,
  };

  if (HAL_RCC_ADCDAC_SetKernelClkPrescaler(HAL_RCC_ADCDAC_PRESCALER4) != HAL_OK)
    return false;
  if (HAL_ADC_SetConfigOverSampling(adc, HAL_ADC_OVS_1, &ovs) != HAL_OK)
    return false;

  /* 1. Measure factory-calibrated internal VREFINT (16x hardware oversampled) to get true VDDA/VREF+. */
  adc_vdda_mv = 3300U;
  if (HAL_ADC_SetConfigChannel(adc, HAL_ADC_CHANNEL_VREFINT, &vref_ch) == HAL_OK
      && HAL_ADC_Start(adc) == HAL_OK
      && HAL_ADC_Calibrate(adc) == HAL_OK)
  {
    LL_ADC_ClearFlag_EOC(ADC1);
    if (HAL_ADC_REG_StartConv(adc) == HAL_OK)
    {
      const uint32_t t0 = HAL_GetTick();
      while (LL_ADC_IsActiveFlag_EOC(ADC1) == 0U && HAL_GetTick() - t0 < 10U) {}
      if (LL_ADC_IsActiveFlag_EOC(ADC1) != 0U)
      {
        const uint32_t vref_raw = (uint32_t)HAL_ADC_REG_ReadConversionData(adc);
        if (vref_raw > 500U && vref_raw < 3500U)
        {
          const uint32_t vdda = LL_ADC_CALC_VREFANALOG_VOLTAGE(vref_raw, LL_ADC_RESOLUTION_12B);
          if (vdda >= 2400U && vdda <= 3600U)
            adc_vdda_mv = (uint16_t)vdda;
        }
      }
      (void)HAL_ADC_REG_StopConv(adc);
    }
    (void)HAL_ADC_Stop(adc);
  }
  state.adc_vdda_mv = adc_vdda_mv;

  /* 2. Configure PA2 (ADC1_IN2) with max 289-cycle sampling + 16x oversampling and run self-calibration. */
  return HAL_ADC_SetConfigChannel(adc, HAL_ADC_CHANNEL_2, &pa2_ch) == HAL_OK
         && HAL_ADC_Start(adc) == HAL_OK
         && HAL_ADC_Calibrate(adc) == HAL_OK;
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
static void rgb_send_now(uint32_t grb)
{
  /* Use 350 and 950 ns pulses in a 1.30 us slot for the XL-1615 (~31 us total, zero HAL_Delay). */
  const uint32_t cycles_per_us = SystemCoreClock / 1000000U;
  const uint32_t bit_cycles = cycles_per_us * 130U / 100U;
  const uint32_t zero_cycles = cycles_per_us * 35U / 100U;
  const uint32_t one_cycles = cycles_per_us * 95U / 100U;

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
  rgb_last_tx_cycles = DWT->CYCCNT;
  rgb_ever_sent = true;
  __set_PRIMASK(primask);
}

static void rgb_poll(void)
{
  if (!rgb_pending || !state.rgb_ready) return;
  /* Enforce >= 250 us latch low interval between frames non-blockingly via DWT. */
  const uint32_t latch_cycles = (SystemCoreClock / 1000000U) * 250U;
  if (rgb_ever_sent && (uint32_t)(DWT->CYCCNT - rgb_last_tx_cycles) < latch_cycles)
    return;
  rgb_pending = false;
  rgb_send_now(rgb_pending_grb);
}

static void rgb_show(void)
{
  static const uint32_t channels[RGB_COLOR_COUNT] = {1U << 8, 1U << 16, 1U, 0U};
  if (state.rgb_ready)
  {
    const uint32_t brightness = (255U * state.rgb_brightness + 50U) / 100U;
    rgb_pending_grb = channels[state.rgb_index] * brightness;
    rgb_pending = true;
    rgb_poll();
  }
}

const char *device_rgb_name(unsigned index)
{
  static const char *const names[RGB_COLOR_COUNT] = {"Red", "Green", "Blue", "Off"};
  return index < RGB_COLOR_COUNT ? names[index] : "Unknown";
}

static void buzzer_output_off(void)
{
  LL_TIM_OC_SetCompareCH2(TIM2, 0U);
  LL_TIM_GenerateEvent_UPDATE(TIM2);
}

static void buzzer_output_hz(uint32_t frequency)
{
  if (state.buzzer_volume == 0U || frequency == 0U)
  {
    buzzer_output_off();
    return;
  }
  const uint32_t period = (PWM_COUNTER_HZ + frequency / 2U) / frequency;
  const uint32_t pulse = (period * state.buzzer_volume + 100U) / 200U;
  LL_TIM_SetAutoReload(TIM2, period - 1U);
  LL_TIM_OC_SetCompareCH2(TIM2, pulse);
  LL_TIM_GenerateEvent_UPDATE(TIM2);
}

static void stop_beep(void)
{
  buzzer_output_off();
  beeping = false;
  melody_steps = NULL;
  melody_count = 0U;
  melody_index = 0U;
}

uint16_t device_buzzer_frequency_hz(void)
{
  if (state.buzzer_tone == DEVICE_BUZZER_TONE_NOTE)
    return device_buzzer_notes[state.buzzer_note < DEVICE_BUZZER_NOTE_COUNT ? state.buzzer_note : 0U].frequency_hz;
  if (state.buzzer_tone == DEVICE_BUZZER_TONE_CUSTOM)
    return state.buzzer_custom_hz >= DEVICE_BUZZER_HZ_MIN ? state.buzzer_custom_hz : BUZZER_FREQUENCY_HZ;
  return device_buzzer_tones[state.buzzer_tone < DEVICE_BUZZER_TONE_COUNT ? state.buzzer_tone : 1U].frequency_hz;
}

static void play_beep(void)
{
  melody_steps = NULL;
  melody_count = 0U;
  melody_index = 0U;
  if (state.buzzer_volume == 0U)
  {
    stop_beep();
    return;
  }

  buzzer_output_hz(device_buzzer_frequency_hz());
  beep_at = HAL_GetTick();
  beep_duration_ms = BUZZER_DURATION_MS;
  beeping = true;
}

bool device_set_key_sound(bool enabled)
{
  if (!state.buzzer_ready) return false;
  if (state.key_sound != enabled)
  {
    state.key_sound = enabled;
    mark_settings_dirty();
  }
  return true;
}

bool device_set_auto_standby(unsigned preset)
{
  if (preset >= DEVICE_STANDBY_COUNT) return false;
  if (state.auto_standby != preset)
  {
    state.auto_standby = (uint8_t)preset;
    mark_settings_dirty();
  }
  return true;
}

uint32_t device_auto_standby_ms(void)
{
  static const uint32_t table[DEVICE_STANDBY_COUNT] = { 0U, 30000U, 60000U, 120000U };
  return state.auto_standby < DEVICE_STANDBY_COUNT ? table[state.auto_standby] : 60000U;
}

const char *device_auto_standby_name(unsigned preset)
{
  static const char *const names[DEVICE_STANDBY_COUNT] = { "Off", "30s", "60s", "120s" };
  return preset < DEVICE_STANDBY_COUNT ? names[preset] : "60s";
}

bool device_set_language(unsigned lang)
{
  if (lang >= DEVICE_LANG_COUNT) return false;
  if (state.language != lang)
  {
    state.language = (uint8_t)lang;
    mark_settings_dirty();
  }
  return true;
}

bool device_use_chinese(void)
{
  return state.language == DEVICE_LANG_ZH && ext_font_ready();
}

void device_play_ui_tick(device_ui_tick_t kind)
{
  if (!state.buzzer_ready || !state.key_sound || state.buzzer_volume == 0U) return;
  /* Never cut off an active boot melody or explicit Play Beep. */
  if (melody_steps != NULL || (beeping && beep_duration_ms >= BUZZER_DURATION_MS)) return;

  uint32_t hz = 3600U;
  uint16_t dur = 6U;
  if (kind == DEVICE_TICK_OK)
  {
    hz = 4400U;
    dur = 10U;
  }
  else if (kind == DEVICE_TICK_BACK)
  {
    hz = 2200U;
    dur = 10U;
  }
  else if (kind == DEVICE_TICK_LIMIT)
  {
    hz = 1600U;
    dur = 14U;
  }
  buzzer_output_hz(hz);
  beep_at = HAL_GetTick();
  beep_duration_ms = dur;
  beeping = true;
}

const char *device_boot_sound_name(unsigned preset)
{
  static const char *const names[DEVICE_BOOT_SOUND_COUNT] = {
    "Off", "DJI", "Triad", "Ding", "Astra", "ESC"
  };
  return preset < DEVICE_BOOT_SOUND_COUNT ? names[preset] : "Off";
}

bool device_play_boot_sound(void)
{
  if (!state.buzzer_ready) return false;
  stop_beep();
  if (state.buzzer_volume == 0U || state.boot_sound == DEVICE_BOOT_SOUND_OFF) return true;

  switch (state.boot_sound)
  {
    case DEVICE_BOOT_SOUND_DJI:
      melody_steps = boot_melody_dji;
      melody_count = sizeof(boot_melody_dji) / sizeof(boot_melody_dji[0]);
      break;
    case DEVICE_BOOT_SOUND_TRIAD:
      melody_steps = boot_melody_triad;
      melody_count = sizeof(boot_melody_triad) / sizeof(boot_melody_triad[0]);
      break;
    case DEVICE_BOOT_SOUND_DING:
      melody_steps = boot_melody_ding;
      melody_count = sizeof(boot_melody_ding) / sizeof(boot_melody_ding[0]);
      break;
    case DEVICE_BOOT_SOUND_ASTRA:
      melody_steps = boot_melody_astra;
      melody_count = sizeof(boot_melody_astra) / sizeof(boot_melody_astra[0]);
      break;
    case DEVICE_BOOT_SOUND_ESC:
      melody_steps = boot_melody_esc;
      melody_count = sizeof(boot_melody_esc) / sizeof(boot_melody_esc[0]);
      break;
    default:
      return true;
  }
  melody_index = 0U;
  melody_step_at = HAL_GetTick();
  buzzer_output_hz(melody_steps[0].freq_hz);
  return true;
}

bool device_set_boot_sound(unsigned preset)
{
  if (!state.buzzer_ready || preset >= DEVICE_BOOT_SOUND_COUNT) return false;
  if (state.boot_sound != preset)
  {
    state.boot_sound = (uint8_t)preset;
    mark_settings_dirty();
    device_record(DEVICE_BOOT_SOUND, true, (int)preset);
  }
  return true;
}

static bool adc_start_nonblocking(void)
{
  hal_adc_handle_t *adc = mx_adc1_gethandle();
  if (!state.adc_ready) return false;
  if (adc_converting) return true;
  LL_ADC_ClearFlag_EOC(ADC1);
  if (HAL_ADC_REG_StartConv(adc) != HAL_OK)
  {
    state.adc_valid = false;
    return false;
  }
  adc_converting = true;
  adc_conv_started_at = HAL_GetTick();
  return true;
}

static void adc_poll(uint32_t now)
{
  if (!adc_converting) return;
  hal_adc_handle_t *adc = mx_adc1_gethandle();
  if (LL_ADC_IsActiveFlag_EOC(ADC1) != 0U)
  {
    state.adc_raw = (uint16_t)HAL_ADC_REG_ReadConversionData(adc);
    (void)HAL_ADC_REG_StopConv(adc);
    state.adc_mv = (uint16_t)(((uint32_t)state.adc_raw * adc_vdda_mv + 2047U) / 4095U);
    state.adc_sample_at = now;
    state.adc_valid = true;
    adc_converting = false;
  }
  else if (now - adc_conv_started_at >= 5U)
  {
    (void)HAL_ADC_REG_StopConv(adc);
    state.adc_valid = false;
    adc_converting = false;
  }
}

static bool read_adc(void)
{
  return adc_start_nonblocking();
}

void device_init(void)
{
  HAL_RCC_TIM2_EnableClock();
  HAL_RCC_TIM12_EnableClock();
  state.buzzer_ready = pwm_init(TIM2, BUZZER_FREQUENCY_HZ, BUZZER_PORT, BUZZER_PIN, HAL_GPIO_AF1_TIM2_CH2);
  state.pwm_ready = pwm_init(TIM12, TEST_PWM_FREQUENCY_HZ, PWM_PORT, PWM_PIN, HAL_GPIO_AF2_TIM12_CH2);
  apply_factory_defaults();
  state.adc_ready = adc_init();
  state.rgb_ready = rgb_init();
  state.flash_ready = ext_flash_init();
  if (state.flash_ready) (void)ext_font_init();

  app_settings_t saved;
  if (settings_load(&saved))
  {
    apply_loaded_settings(&saved);
  }
  if (state.pwm_ready)
  {
    apply_pwm();
  }
  rgb_show();
  adc_at = HAL_GetTick();
  (void)read_adc();
  (void)device_play_boot_sound();
  device_record(DEVICE_BOOT, true, 0);
}

void device_poll(uint32_t now)
{
  if (melody_steps != NULL)
  {
    if (now - melody_step_at >= melody_steps[melody_index].duration_ms)
    {
      ++melody_index;
      if (melody_index >= melody_count)
      {
        stop_beep();
      }
      else
      {
        melody_step_at = now;
        buzzer_output_hz(melody_steps[melody_index].freq_hz);
      }
    }
  }
  else if (beeping && now - beep_at >= beep_duration_ms)
  {
    stop_beep();
  }
  if (settings_dirty && now - settings_dirty_at >= 2000U)
  {
    (void)device_save_settings();
  }
  settings_poll(now);
  ext_flash_poll(now);
  rgb_poll();
  adc_poll(now);
  if (now - adc_at >= 250U)
  {
    adc_at = now;
    (void)adc_start_nonblocking();
  }
}

const device_state_t *device_state(void)
{
  return &state;
}

void device_record(device_action_t action, bool success, int value)
{
  events[event_head] = (device_event_t){ HAL_GetTick(), action, value, success };
  event_head = (event_head + 1U) % EVENT_COUNT;
  if (event_count < EVENT_COUNT)
  {
    ++event_count;
  }
}

bool device_read_event(unsigned newest_offset, device_event_t *event)
{
  if (newest_offset >= event_count)
  {
    return false;
  }
  *event = events[(event_head + EVENT_COUNT - 1U - newest_offset) % EVENT_COUNT];
  return true;
}

const char *device_action_name(device_action_t action)
{
  static const char *const names[] = {
    "BOOT", "ADC", "PWM ON", "PWM OFF", "PWM", "BEEP", "RGB", "FLASH",
    "TFT PATTERN", "UART ERROR", "PWM DUTY", "UART CONFIG", "UART TEST",
    "BUZZER TONE", "BUZZER VOL", "RGB LEVEL", "PWM FREQ", "BOOT SFX"
  };
  return (unsigned)action < sizeof(names)/sizeof(names[0]) ? names[action] : "UNKNOWN";
}

static void apply_pwm(void)
{
  const uint32_t freq = state.pwm_freq_hz ? state.pwm_freq_hz : TEST_PWM_FREQUENCY_HZ;
  const uint32_t period = (PWM_COUNTER_HZ + freq / 2U) / freq;
  LL_TIM_SetAutoReload(TIM12, period > 1U ? period - 1U : 1U);
  LL_TIM_OC_SetCompareCH2(TIM12, state.pwm_on ? (period * state.pwm_duty / 100U) : 0U);
  LL_TIM_GenerateEvent_UPDATE(TIM12);
}

bool device_set_pwm_duty(uint8_t duty)
{
  if (!state.pwm_ready || duty > 100U)
  {
    return false;
  }
  if (state.pwm_duty != duty)
  {
    state.pwm_duty = duty;
    apply_pwm();
    mark_settings_dirty();
    device_record(DEVICE_PWM_DUTY, true, duty);
  }
  return true;
}

bool device_set_pwm_freq(uint32_t freq_hz)
{
  if (!state.pwm_ready || freq_hz < 100U || freq_hz > 50000U)
  {
    return false;
  }
  if (state.pwm_freq_hz != freq_hz)
  {
    state.pwm_freq_hz = freq_hz;
    apply_pwm();
    mark_settings_dirty();
    device_record(DEVICE_PWM_FREQ, true, (int)freq_hz);
  }
  return true;
}

bool device_set_buzzer_tone(unsigned tone)
{
  if (!state.buzzer_ready || tone >= DEVICE_BUZZER_TONE_COUNT)
  {
    return false;
  }
  if (state.buzzer_tone != tone)
  {
    state.buzzer_tone = (uint8_t)tone;
    mark_settings_dirty();
    device_record(DEVICE_BUZZER_TONE, true, device_buzzer_frequency_hz());
  }
  return true;
}

bool device_set_buzzer_note(unsigned note)
{
  if (!state.buzzer_ready || note >= DEVICE_BUZZER_NOTE_COUNT)
  {
    return false;
  }
  if (state.buzzer_note != note || state.buzzer_tone != DEVICE_BUZZER_TONE_NOTE)
  {
    state.buzzer_note = (uint8_t)note;
    state.buzzer_tone = DEVICE_BUZZER_TONE_NOTE;
    mark_settings_dirty();
    device_record(DEVICE_BUZZER_TONE, true, device_buzzer_frequency_hz());
  }
  return true;
}

bool device_set_buzzer_custom_hz(uint16_t freq_hz)
{
  if (!state.buzzer_ready || freq_hz < DEVICE_BUZZER_HZ_MIN || freq_hz > DEVICE_BUZZER_HZ_MAX)
  {
    return false;
  }
  if (state.buzzer_custom_hz != freq_hz || state.buzzer_tone != DEVICE_BUZZER_TONE_CUSTOM)
  {
    state.buzzer_custom_hz = freq_hz;
    state.buzzer_tone = DEVICE_BUZZER_TONE_CUSTOM;
    mark_settings_dirty();
    device_record(DEVICE_BUZZER_TONE, true, freq_hz);
  }
  return true;
}

bool device_set_buzzer_volume(uint8_t volume)
{
  if (!state.buzzer_ready || volume > 100U)
  {
    return false;
  }
  if (state.buzzer_volume != volume)
  {
    state.buzzer_volume = volume;
    if (volume == 0U) stop_beep();
    mark_settings_dirty();
    device_record(DEVICE_BUZZER_VOLUME, true, volume);
  }
  return true;
}

bool device_set_rgb_color(unsigned index)
{
  if (!state.rgb_ready || index >= RGB_COLOR_COUNT)
  {
    return false;
  }
  if (state.rgb_index != index)
  {
    state.rgb_index = (uint8_t)index;
    rgb_show();
    mark_settings_dirty();
    device_record(DEVICE_RGB_NEXT, true, (int)index);
  }
  return true;
}

bool device_set_rgb_brightness(uint8_t brightness)
{
  if (!state.rgb_ready || brightness > 100U)
  {
    return false;
  }
  if (state.rgb_brightness != brightness)
  {
    state.rgb_brightness = brightness;
    rgb_show();
    mark_settings_dirty();
    device_record(DEVICE_RGB_BRIGHTNESS, true, brightness);
  }
  return true;
}

bool device_execute(device_action_t action)
{
  bool ok = false;
  int value = 0;
  switch (action)
  {
    case DEVICE_ADC_READ:
      adc_at = HAL_GetTick();
      ok = read_adc();
      value = ok ? state.adc_mv : 0;
      break;
    case DEVICE_PWM_ON:
    case DEVICE_PWM_OFF:
    case DEVICE_PWM_TOGGLE:
      if (state.pwm_ready)
      {
        state.pwm_on = action == DEVICE_PWM_TOGGLE ? !state.pwm_on : action == DEVICE_PWM_ON;
        apply_pwm();
        mark_settings_dirty();
        ok = true;
        value = state.pwm_on;
      }
      break;
    case DEVICE_BEEP:
      if (state.buzzer_ready)
      {
        play_beep();
        value = state.buzzer_volume;
        ok = true;
      }
      break;
    case DEVICE_RGB_NEXT:
      if (state.rgb_ready)
      {
        state.rgb_index = (uint8_t)((state.rgb_index + 1U) % RGB_COLOR_COUNT);
        rgb_show();
        mark_settings_dirty();
        value = state.rgb_index;
        ok = true;
      }
      break;
    case DEVICE_FLASH_STATUS:
      ok = ext_flash_start_selftest();
      value = state.flash_ready ? 1 : 0;
      break;
    case DEVICE_TFT_PATTERN:
      ok = tft_test_request();
      break;
    default:
      break;
  }
  device_record(action, ok, value);
  return ok;
}
