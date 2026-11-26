//
// Astra UI Lite draw driver adapted for STM32C542 240x135 ST7789V TFT + U8g2.
// Based on https://github.com/AstraThreshold/oled-ui-astra-lite
//

#ifndef ASTRA_UI_DRAW_DRIVER_H
#define ASTRA_UI_DRAW_DRIVER_H

#include "stm32c5xx_hal.h"
#include "u8g2.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OLED_WIDTH  240
#define OLED_HEIGHT 135

/* Palette tone indices for 8x4 accent color cells on the RGB565 TFT. */
typedef enum {
  ASTRA_TONE_NEUTRAL = 0,
  ASTRA_TONE_BLUE,
  ASTRA_TONE_MINT,
  ASTRA_TONE_AMBER,
  ASTRA_TONE_ROSE,
  ASTRA_TONE_SLATE,
  ASTRA_TONE_TEST_RED,
  ASTRA_TONE_TEST_GREEN,
  ASTRA_TONE_TEST_BLUE,
  ASTRA_TONE_TEST_WHITE,
  ASTRA_TONE_BENCH_A,
  ASTRA_TONE_BENCH_B,
  ASTRA_TONE_GRAY_BASE,
  ASTRA_TONE_GRAY_COUNT = 15,
  ASTRA_TONE_COUNT = ASTRA_TONE_GRAY_BASE + ASTRA_TONE_GRAY_COUNT
} astra_tone_t;

extern u8g2_t astra_u8g2;
extern const uint8_t u8g2_font_jbm_17_tr[];
extern const uint8_t u8g2_font_jbm_19b_tr[];

#define ASTRA_FONT_BODY      u8g2_font_jbm_17_tr
#define ASTRA_FONT_TITLE     u8g2_font_jbm_19b_tr
#define u8g2_font_my_chinese ASTRA_FONT_BODY

void astra_ui_driver_init(void);
void astra_driver_clear_canvas(void);
void astra_driver_set_accent(int16_t x, int16_t y, int16_t w, int16_t h, astra_tone_t tone);
uint8_t *astra_driver_canvas_buffer(void);
uint8_t *astra_driver_color_buffer(void);

void astra_drv_draw_pixel(int16_t x, int16_t y);
void astra_drv_draw_circle(int16_t x, int16_t y, int16_t r);
void astra_drv_draw_disc(int16_t x, int16_t y, int16_t r);
void astra_drv_draw_pill_box(int16_t x, int16_t cy, int16_t w, int16_t r);
void astra_drv_draw_pill_frame(int16_t x, int16_t cy, int16_t w, int16_t r);
void astra_drv_draw_r_box(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r);
void astra_drv_draw_box(int16_t x, int16_t y, int16_t w, int16_t h);
void astra_drv_draw_frame(int16_t x, int16_t y, int16_t w, int16_t h);
void astra_drv_draw_r_frame(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r);
void astra_drv_draw_h_line(int16_t x, int16_t y, int16_t l);
void astra_drv_draw_v_line(int16_t x, int16_t y, int16_t h);
void astra_drv_draw_line(int16_t x1, int16_t y1, int16_t x2, int16_t y2);
void astra_drv_draw_h_dotted_line(int16_t x, int16_t y, int16_t l);
void astra_drv_draw_v_dotted_line(int16_t x, int16_t y, int16_t h);
void astra_drv_draw_bmp(int16_t x, int16_t y, int16_t w, int16_t h, const uint8_t *bitmap);
void astra_drv_draw_str(int16_t x, int16_t y, const char *str);
void astra_drv_draw_utf8(int16_t x, int16_t y, const char *str);
int16_t astra_drv_utf8_width(const char *str);

#define get_ticks()                       HAL_GetTick()
#define delay(ms)                         HAL_Delay(ms)
#define oled_set_font(font)               u8g2_SetFont(&astra_u8g2, (const uint8_t *)(font))
#define oled_draw_str(x, y, str)          astra_drv_draw_utf8((int16_t)(x), (int16_t)(y), (str))
#define oled_draw_UTF8(x, y, str)         astra_drv_draw_utf8((int16_t)(x), (int16_t)(y), (str))
#define oled_get_str_width(str)           astra_drv_utf8_width((str))
#define oled_get_UTF8_width(str)          astra_drv_utf8_width((str))
#define oled_get_str_height()             ((int16_t)u8g2_GetAscent(&astra_u8g2))
#define oled_draw_pixel(x, y)             astra_drv_draw_pixel((int16_t)(x), (int16_t)(y))
#define oled_draw_circle(x, y, r)         astra_drv_draw_circle((int16_t)(x), (int16_t)(y), (int16_t)(r))
#define oled_draw_R_box(x, y, w, h, r)    astra_drv_draw_r_box((int16_t)(x), (int16_t)(y), (int16_t)(w), (int16_t)(h), (int16_t)(r))
#define oled_draw_box(x, y, w, h)         astra_drv_draw_box((int16_t)(x), (int16_t)(y), (int16_t)(w), (int16_t)(h))
#define oled_draw_frame(x, y, w, h)       astra_drv_draw_frame((int16_t)(x), (int16_t)(y), (int16_t)(w), (int16_t)(h))
#define oled_draw_R_frame(x, y, w, h, r)  astra_drv_draw_r_frame((int16_t)(x), (int16_t)(y), (int16_t)(w), (int16_t)(h), (int16_t)(r))
#define oled_draw_H_line(x, y, l)         astra_drv_draw_h_line((int16_t)(x), (int16_t)(y), (int16_t)(l))
#define oled_draw_V_line(x, y, h)         astra_drv_draw_v_line((int16_t)(x), (int16_t)(y), (int16_t)(h))
#define oled_draw_line(x1, y1, x2, y2)    astra_drv_draw_line((int16_t)(x1), (int16_t)(y1), (int16_t)(x2), (int16_t)(y2))
#define oled_draw_H_dotted_line(x, y, l)  astra_drv_draw_h_dotted_line((int16_t)(x), (int16_t)(y), (int16_t)(l))
#define oled_draw_V_dotted_line(x, y, h)  astra_drv_draw_v_dotted_line((int16_t)(x), (int16_t)(y), (int16_t)(h))
#define oled_draw_bMP(x, y, w, h, bitMap) astra_drv_draw_bmp((int16_t)(x), (int16_t)(y), (int16_t)(w), (int16_t)(h), (bitMap))
#define oled_set_draw_color(color)        u8g2_SetDrawColor(&astra_u8g2, (uint8_t)(color))
#define oled_set_font_mode(mode)          u8g2_SetFontMode(&astra_u8g2, (uint8_t)(mode))
#define oled_set_font_direction(dir)      u8g2_SetFontDirection(&astra_u8g2, (uint8_t)(dir))
#define oled_clear_buffer()               astra_driver_clear_canvas()
#define oled_send_buffer()                ((void)0)
#define oled_send_area_buffer(x, y, w, h) ((void)0)

#ifdef __cplusplus
}
#endif

#endif /* ASTRA_UI_DRAW_DRIVER_H */
