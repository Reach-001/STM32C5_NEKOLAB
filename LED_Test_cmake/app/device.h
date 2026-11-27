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
  DEVICE_UART_ERROR,
  DEVICE_PWM_DUTY,
  DEVICE_UART_CONFIG,
  DEVICE_UART_TEST,
  DEVICE_BUZZER_TONE,
  DEVICE_BUZZER_VOLUME,
  DEVICE_RGB_BRIGHTNESS,
  DEVICE_PWM_FREQ,
  DEVICE_BOOT_SOUND
} device_action_t;

typedef struct {
  bool adc_ready, adc_valid, pwm_ready, pwm_on, buzzer_ready, rgb_ready, key_sound, flash_ready;
  uint16_t adc_raw, adc_mv, adc_vdda_mv;
  uint32_t pwm_freq_hz;
  uint16_t buzzer_custom_hz;
  uint8_t rgb_index, rgb_brightness, pwm_duty;
  uint8_t buzzer_tone, buzzer_note, buzzer_volume, boot_sound, auto_standby, language;
  uint32_t adc_sample_at;
} device_state_t;

typedef struct {
  uint32_t time_ms;
  device_action_t action;
  int value;
  bool success;
} device_event_t;

enum {
  DEVICE_BUZZER_TONE_LOW = 0,
  DEVICE_BUZZER_TONE_MID = 1,
  DEVICE_BUZZER_TONE_HIGH = 2,
  DEVICE_BUZZER_TONE_NOTE = 3,
  DEVICE_BUZZER_TONE_CUSTOM = 4,
  DEVICE_BUZZER_TONE_COUNT = 5,
  DEVICE_BUZZER_NOTE_COUNT = 7,
  DEVICE_BUZZER_HZ_MIN = 200,
  DEVICE_BUZZER_HZ_MAX = 8000,
  DEVICE_BOOT_SOUND_OFF = 0,
  DEVICE_BOOT_SOUND_DJI = 1,
  DEVICE_BOOT_SOUND_TRIAD = 2,
  DEVICE_BOOT_SOUND_DING = 3,
  DEVICE_BOOT_SOUND_ASTRA = 4,
  DEVICE_BOOT_SOUND_ESC = 5,
  DEVICE_BOOT_SOUND_COUNT = 6,
  DEVICE_STANDBY_OFF = 0,
  DEVICE_STANDBY_30S = 1,
  DEVICE_STANDBY_60S = 2,
  DEVICE_STANDBY_120S = 3,
  DEVICE_STANDBY_COUNT = 4,
  DEVICE_LANG_ZH = 0,
  DEVICE_LANG_EN = 1,
  DEVICE_LANG_COUNT = 2,
};

typedef struct {
  const char *name;
  uint16_t frequency_hz;
} device_buzzer_tone_t;

extern const device_buzzer_tone_t device_buzzer_tones[DEVICE_BUZZER_TONE_COUNT];
extern const device_buzzer_tone_t device_buzzer_notes[DEVICE_BUZZER_NOTE_COUNT];

void device_init(void);
void device_poll(uint32_t now);
const device_state_t *device_state(void);
bool device_execute(device_action_t action);
bool device_set_pwm_duty(uint8_t duty);
bool device_set_pwm_freq(uint32_t freq_hz);
bool device_set_buzzer_tone(unsigned tone);
bool device_set_buzzer_note(unsigned note);
bool device_set_buzzer_custom_hz(uint16_t freq_hz);
uint16_t device_buzzer_frequency_hz(void);
bool device_set_buzzer_volume(uint8_t volume);
bool device_set_boot_sound(unsigned preset);
bool device_play_boot_sound(void);
const char *device_boot_sound_name(unsigned preset);
typedef enum {
  DEVICE_TICK_STEP = 0,
  DEVICE_TICK_OK,
  DEVICE_TICK_BACK,
  DEVICE_TICK_LIMIT,
} device_ui_tick_t;

bool device_set_key_sound(bool enabled);
bool device_set_auto_standby(unsigned preset);
uint32_t device_auto_standby_ms(void);
const char *device_auto_standby_name(unsigned preset);
bool device_set_language(unsigned lang);
bool device_use_chinese(void);
void device_play_ui_tick(device_ui_tick_t kind);
void device_set_silent_restore(bool silent);
bool device_save_settings(void);
bool device_reset_settings(void);
uint16_t device_settings_saved_count(void);
bool device_set_rgb_color(unsigned index);
bool device_set_rgb_brightness(uint8_t brightness);
const char *device_rgb_name(unsigned index);
void device_record(device_action_t action, bool success, int value);
bool device_read_event(unsigned newest_offset, device_event_t *event);
const char *device_action_name(device_action_t action);

#ifdef __cplusplus
}
#endif

#endif
