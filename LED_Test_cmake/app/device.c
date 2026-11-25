#include "device.h"
#include "main.h"
#include "stm32c5xx_ll_tim.h"
#include "tft_measure.h"
#include "tft_probe.h"
#include "tft_test.h"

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

static device_state_t state;
static device_event_t events[EVENT_COUNT];
static unsigned event_head, event_count;
static uint32_t beep_at, adc_at;
static bool beeping;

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


static void rgb_show(void)
{
  static const uint32_t channels[RGB_COLOR_COUNT] = {1U << 8, 1U << 16, 1U, 0U};
  if (state.rgb_ready)
  {
    const uint32_t brightness = (255U * state.rgb_brightness + 50U) / 100U;
    rgb_send(channels[state.rgb_index] * brightness);
  }
}

const char *device_rgb_name(unsigned index)
{
  static const char *const names[RGB_COLOR_COUNT] = {"Red", "Green", "Blue", "Off"};
  return index < RGB_COLOR_COUNT ? names[index] : "Unknown";
}

static void stop_beep(void)
{
  LL_TIM_OC_SetCompareCH2(TIM2, 0U);
  LL_TIM_GenerateEvent_UPDATE(TIM2);
  beeping = false;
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
  if (state.buzzer_volume == 0U)
  {
    stop_beep();
    return;
  }

  const uint32_t frequency = device_buzzer_frequency_hz();
  const uint32_t period = (PWM_COUNTER_HZ + frequency / 2U) / frequency;
  const uint32_t pulse = (period * state.buzzer_volume + 100U) / 200U;

  LL_TIM_SetAutoReload(TIM2, period - 1U);
  LL_TIM_OC_SetCompareCH2(TIM2, pulse);
  LL_TIM_GenerateEvent_UPDATE(TIM2);

  beep_at = HAL_GetTick();
  beeping = true;
}

static bool read_adc(void)
{
  hal_adc_handle_t *adc = mx_adc1_gethandle();
  state.adc_valid = false;
  if (!state.adc_ready || HAL_ADC_REG_StartConv(adc) != HAL_OK)
  {
    return false;
  }
  if (HAL_ADC_REG_PollForConv(adc, 2U) != HAL_OK)
  {
    (void)HAL_ADC_REG_StopConv(adc);
    return false;
  }
  state.adc_raw = (uint16_t)HAL_ADC_REG_ReadConversionData(adc);
  state.adc_mv = (uint16_t)(((uint32_t)state.adc_raw * 3300U + 2047U) / 4095U);
  state.adc_sample_at = HAL_GetTick();
  state.adc_valid = true;
  return true;
}

void device_init(void)
{
  HAL_RCC_TIM2_EnableClock();
  HAL_RCC_TIM12_EnableClock();
  state.buzzer_ready = pwm_init(TIM2, BUZZER_FREQUENCY_HZ, BUZZER_PORT, BUZZER_PIN, HAL_GPIO_AF1_TIM2_CH2);
  state.pwm_ready = pwm_init(TIM12, TEST_PWM_FREQUENCY_HZ, PWM_PORT, PWM_PIN, HAL_GPIO_AF2_TIM12_CH2);
  state.pwm_freq_hz = TEST_PWM_FREQUENCY_HZ;
  state.pwm_duty = 50U;
  state.buzzer_tone = DEVICE_BUZZER_TONE_MID;
  state.buzzer_note = 0U;
  state.buzzer_custom_hz = BUZZER_FREQUENCY_HZ;
  state.buzzer_volume = 60U;
  state.rgb_brightness = 10U;
  state.adc_ready = adc_init();
  state.rgb_ready = rgb_init();
  rgb_show();
  adc_at = HAL_GetTick();
  (void)read_adc();
  device_record(DEVICE_BOOT, true, 0);
}

void device_poll(uint32_t now)
{
  if (beeping && now - beep_at >= BUZZER_DURATION_MS)
  {
    stop_beep();
  }
  if (now - adc_at >= 1000U)
  {
    adc_at = now;
    (void)read_adc();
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
    "TFT PATTERN", "TFT PROBE", "TFT PINS", "UART ERROR", "PWM DUTY", "UART CONFIG", "UART TEST",
    "BUZZER TONE", "BUZZER VOL", "RGB LEVEL", "PWM FREQ"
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
    if (volume == 0U && beeping) stop_beep();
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
        value = state.rgb_index;
        ok = true;
      }
      break;
    case DEVICE_TFT_PATTERN:
      ok = !tft_probe_busy() && !tft_measure_busy() && tft_test_request();
      break;
    case DEVICE_TFT_PROBE:
      ok = !tft_measure_busy() && !tft_probe_busy() && tft_test_idle()
           && tft_use_default_bus() && tft_probe_start();
      break;
    case DEVICE_TFT_MEASURE:
      if (tft_measure_busy())
      {
        tft_measure_stop();
        ok = true;
      }
      else
      {
        ok = !tft_probe_busy() && tft_test_idle() && tft_use_default_bus() && tft_measure_start();
      }
      value = tft_measure_busy();
      break;
    default:
      break;
  }
  device_record(action, ok, value);
  return ok;
}
