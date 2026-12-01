#ifndef APP_SETTINGS_H
#define APP_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
  uint32_t pwm_freq_hz;
  uint16_t buzzer_custom_hz;
  uint8_t pwm_on;
  uint8_t pwm_duty;
  uint8_t buzzer_tone;
  uint8_t buzzer_note;
  uint8_t buzzer_volume;
  uint8_t boot_sound;
  uint8_t rgb_index;
  uint8_t rgb_brightness;
  uint8_t uart_packed[3]; /* USART1, UART4, UART5: bit7=en, bits6..4=baud_idx, bits1..0=fmt */
  uint8_t key_sound_mode; /* 0 = default(ON), 1 = OFF, 2 = ON */
  uint8_t standby_mode;   /* 0 = default(60s), 1 = Off, 2 = 30s, 3 = 60s, 4 = 120s */
  uint8_t lang_mode;      /* 0 = default(ZH if font ready), 1 = EN, 2 = ZH */
} app_settings_t;

bool settings_load(app_settings_t *out);
bool settings_save(const app_settings_t *in);
bool settings_erase(void);
void settings_poll(uint32_t now);
bool settings_busy(void);
uint16_t settings_save_count(void);

#ifdef __cplusplus
}
#endif

#endif /* APP_SETTINGS_H */
