#ifndef APP_DEVICE_H
#define APP_DEVICE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  DEVICE_BOOT,
  DEVICE_ADC_READ,
  DEVICE_PWM_ON,
  DEVICE_PWM_OFF,
  DEVICE_PWM_TOGGLE,
  DEVICE_BEEP,
  DEVICE_RGB_NEXT,
  DEVICE_FLASH_STATUS,
  DEVICE_TFT_PATTERN,
  DEVICE_TFT_PROBE,
  DEVICE_TFT_MEASURE,
  DEVICE_UART_ERROR,
  DEVICE_PWM_DUTY,
  DEVICE_UART_CONFIG,
  DEVICE_UART_TEST,
  DEVICE_BUZZER_TONE,
  DEVICE_BUZZER_VOLUME,
  DEVICE_RGB_BRIGHTNESS
} device_action_t;

typedef struct {
  bool adc_ready, adc_valid, pwm_ready, pwm_on, buzzer_ready, rgb_ready;
  uint16_t adc_raw, adc_mv;
  uint8_t rgb_index, rgb_brightness, pwm_duty;
  uint8_t buzzer_tone, buzzer_volume;
  uint32_t adc_sample_at;
} device_state_t;

typedef struct {
  uint32_t time_ms;
  device_action_t action;
  int value;
  bool success;
} device_event_t;

enum { DEVICE_BUZZER_TONE_COUNT = 3 };

typedef struct {
  const char *name;
  uint16_t frequency_hz;
} device_buzzer_tone_t;

extern const device_buzzer_tone_t device_buzzer_tones[DEVICE_BUZZER_TONE_COUNT];

void device_init(void);
void device_poll(uint32_t now);
const device_state_t *device_state(void);
bool device_execute(device_action_t action);
bool device_set_pwm_duty(uint8_t duty);
bool device_set_buzzer_tone(unsigned tone);
bool device_set_buzzer_volume(uint8_t volume);
bool device_set_rgb_brightness(uint8_t brightness);
const char *device_rgb_name(unsigned index);
void device_record(device_action_t action, bool success, int value);
bool device_read_event(unsigned newest_offset, device_event_t *event);
const char *device_action_name(device_action_t action);

#ifdef __cplusplus
}
#endif

#endif
