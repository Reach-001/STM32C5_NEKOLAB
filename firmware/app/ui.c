#include "ui.h"
#include "astra_ui_core.h"
#include "astra_ui_drawer.h"
#include "astra_ui_item.h"
#include "console.h"
#include "device.h"
#include "ext_flash.h"
#include "ext_font.h"
#include "identity.h"
#include "scheduler.h"
#include "stm32c5xx.h"
#include "stm32c5xx_hal.h"
#include "tft_test.h"
#include "uart_debug.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
  TILE_ROWS = (LCD_HEIGHT + 7U) / 8U,
  FRAME_BYTES = LCD_WIDTH * TILE_ROWS,
  STRIP_ROWS = 8U,
  COLOR_WIDTH = 8U,
  COLOR_CELL_ROWS = 4U,
  COLOR_COLUMNS = LCD_WIDTH / COLOR_WIDTH,
  COLOR_ROWS = (LCD_HEIGHT + COLOR_CELL_ROWS - 1U) / COLOR_CELL_ROWS,
  RENDER_INTERVAL_MS = 16U,
  INPUT_RENDER_MIN_MS = 8U,
  LIVE_REFRESH_MS = 100U,
  BACKGROUND_RGB565 = 0x0843U,
  MARGIN = 8,
  HEADER_LINE = 24,
  FOOTER_LINE = 114,
  ADC_HISTORY_LEN = 64,
};

/* ---------- Palette & Double-Buffered DMA Dirty-Strip TFT Flush ---------- */

static uint16_t palette[ASTRA_TONE_COUNT];
static uint8_t displayed[FRAME_BYTES];
static uint8_t displayed_colors[COLOR_ROWS * COLOR_COLUMNS];
static uint8_t strip[2][LCD_WIDTH * STRIP_ROWS * 2U] __attribute__((aligned(4)));

typedef struct
{
  uint16_t x, y, w, h;
  unsigned tile_offset;
  unsigned first_cell, end_cell;
  unsigned mask;
  bool interlaced_row;
} strip_job_t;

static uint8_t prep_buf;
static bool prep_ready;
static strip_job_t prep_job;

enum { UI_EVENT_QUEUE_SIZE = 16 };
static ui_event_t event_queue[UI_EVENT_QUEUE_SIZE];
static volatile uint8_t ev_head, ev_tail;

static bool started;
static bool displayed_valid;
static bool flushing;
static bool input_pending;
static bool content_written;
static bool benchmark_full;
static bool benchmark_interlaced;
static bool benchmark_field_odd;
static bool benchmark_phase;

static unsigned next_y;
static unsigned next_x;
static uint32_t last_render;
static uint32_t fps_since;
static unsigned updated_frames;
static unsigned current_fps;

static void init_palette(void)
{
  palette[ASTRA_TONE_NEUTRAL]    = 0xCE79U; /* Soft cool silver for unselected items */
  palette[ASTRA_TONE_BLUE]       = 0x7DDFU;
  palette[ASTRA_TONE_MINT]       = 0x6F58U;
  palette[ASTRA_TONE_AMBER]      = 0xFDF2U;
  palette[ASTRA_TONE_ROSE]       = 0xFCB7U;
  palette[ASTRA_TONE_SLATE]      = 0x94D3U;
  palette[ASTRA_TONE_TEST_RED]   = 0xF800U;
  palette[ASTRA_TONE_TEST_GREEN] = 0x07E0U;
  palette[ASTRA_TONE_TEST_BLUE]  = 0x001FU;
  palette[ASTRA_TONE_TEST_WHITE] = 0xFFFFU;
  palette[ASTRA_TONE_BENCH_A]    = 0x632CU;
  palette[ASTRA_TONE_BENCH_B]    = 0x6B6DU;
  for (unsigned i = 0; i < ASTRA_TONE_GRAY_COUNT; ++i)
  {
    const unsigned v = 255U * i / (ASTRA_TONE_GRAY_COUNT - 1U);
    palette[ASTRA_TONE_GRAY_BASE + i] = (uint16_t)(((v >> 3U) << 11U) | ((v >> 2U) << 5U) | (v >> 3U));
  }
}

static astra_tone_t rgb_index_tone(unsigned idx)
{
  switch (idx)
  {
    case 0U: return ASTRA_TONE_TEST_RED;
    case 1U: return ASTRA_TONE_TEST_GREEN;
    case 2U: return ASTRA_TONE_TEST_BLUE;
    default: return ASTRA_TONE_SLATE;
  }
}

static bool interlaced_active(void)
{
  return benchmark_interlaced && astra_exit_animation_finished;
}

static void start_flush(void)
{
  next_x = 0U;
  next_y = (interlaced_active() && benchmark_field_odd) ? 1U : 0U;
  prep_ready = false;
  flushing = true;
  content_written = false;
}

static bool cell_changed(const uint8_t *canvas, const uint8_t *colors,
                         unsigned tile_offset, unsigned y_start, unsigned count, unsigned cell)
{
  const unsigned start = tile_offset + cell * COLOR_WIDTH;
  const unsigned mask = ((1U << count) - 1U) << (y_start % 8U);
  unsigned retint_mask = 0U;
  for (unsigned y = y_start; y < y_start + count; y += COLOR_CELL_ROWS)
  {
    const unsigned color_index = (y / COLOR_CELL_ROWS) * COLOR_COLUMNS + cell;
    const unsigned bits = (y_start + count - y < COLOR_CELL_ROWS) ? (y_start + count - y) : COLOR_CELL_ROWS;
    if (colors[color_index] != displayed_colors[color_index])
      retint_mask |= ((1U << bits) - 1U) << (y % 8U);
  }
  for (unsigned x = start; x < start + COLOR_WIDTH; ++x)
  {
    if ((((canvas[x] ^ displayed[x]) & mask) | (canvas[x] & retint_mask)) != 0U)
      return true;
  }
  return false;
}

static bool prepare_next_strip(void)
{
  const uint8_t *canvas = astra_driver_canvas_buffer();
  const uint8_t *colors = astra_driver_color_buffer();
  uint8_t *dst = strip[prep_buf];

  if (interlaced_active())
  {
    if (next_y >= LCD_HEIGHT) return false;
    const unsigned tile_offset = (next_y / 8U) * LCD_WIDTH;
    const unsigned color_offset = (next_y / COLOR_CELL_ROWS) * COLOR_COLUMNS;
    const unsigned pixel_mask = 1U << (next_y % 8U);
    unsigned offset = 0U;
    for (unsigned cell = 0; cell < COLOR_COLUMNS; ++cell)
    {
      const uint16_t color = palette[colors[color_offset + cell]];
      for (unsigned x = cell * COLOR_WIDTH; x < (cell + 1U) * COLOR_WIDTH; ++x)
      {
        const uint16_t pixel = (canvas[tile_offset + x] & pixel_mask) ? color : BACKGROUND_RGB565;
        dst[offset++] = (uint8_t)(pixel >> 8U);
        dst[offset++] = (uint8_t)pixel;
      }
    }
    prep_job.x = 0U;
    prep_job.y = (uint16_t)next_y;
    prep_job.w = LCD_WIDTH;
    prep_job.h = 1U;
    prep_job.interlaced_row = true;
    next_y += 2U;
    prep_ready = true;
    return true;
  }

  while (next_y < LCD_HEIGHT)
  {
    const unsigned count = (LCD_HEIGHT - next_y < STRIP_ROWS) ? (LCD_HEIGHT - next_y) : STRIP_ROWS;
    const unsigned mask = ((1U << count) - 1U) << (next_y % 8U);
    const unsigned tile_offset = (next_y / 8U) * LCD_WIDTH;

    unsigned first_cell = next_x;
    unsigned end_cell = COLOR_COLUMNS;
    if (displayed_valid)
    {
      while (first_cell < COLOR_COLUMNS && !cell_changed(canvas, colors, tile_offset, next_y, count, first_cell))
        ++first_cell;
      end_cell = first_cell;
      for (unsigned cell = first_cell; cell < COLOR_COLUMNS; ++cell)
      {
        if (cell_changed(canvas, colors, tile_offset, next_y, count, cell))
          end_cell = cell + 1U;
        if (cell >= end_cell + 1U)
          break;
      }
    }
    if (first_cell >= COLOR_COLUMNS)
    {
      next_y += count;
      next_x = 0U;
      continue;
    }

    const unsigned first = first_cell * COLOR_WIDTH;
    const unsigned end = end_cell * COLOR_WIDTH;
    unsigned offset = 0U;
    for (unsigned y = next_y; y < next_y + count; ++y)
    {
      const unsigned color_offset = (y / COLOR_CELL_ROWS) * COLOR_COLUMNS;
      const unsigned pixel_mask = 1U << (y % 8U);
      for (unsigned cell = first_cell; cell < end_cell; ++cell)
      {
        const uint16_t color = palette[colors[color_offset + cell]];
        for (unsigned x = cell * COLOR_WIDTH; x < (cell + 1U) * COLOR_WIDTH; ++x)
        {
          const uint16_t pixel = (canvas[tile_offset + x] & pixel_mask) ? color : BACKGROUND_RGB565;
          dst[offset++] = (uint8_t)(pixel >> 8U);
          dst[offset++] = (uint8_t)pixel;
        }
      }
    }

    prep_job.x = (uint16_t)first;
    prep_job.y = (uint16_t)next_y;
    prep_job.w = (uint16_t)(end - first);
    prep_job.h = (uint16_t)count;
    prep_job.tile_offset = tile_offset;
    prep_job.first_cell = first_cell;
    prep_job.end_cell = end_cell;
    prep_job.mask = mask;
    prep_job.interlaced_row = false;
    next_x = end_cell;
    prep_ready = true;
    return true;
  }
  return false;
}

static void flush_strip(void)
{
  /* 1. If a pre-rendered strip is ready and SPI1 DMA is idle, launch async DMA immediately. */
  if (prep_ready && !tft_dma_busy())
  {
    const uint8_t *canvas = astra_driver_canvas_buffer();
    const uint8_t *colors = astra_driver_color_buffer();
    if (!tft_write_rgb565_async(prep_job.x, prep_job.y, prep_job.w, prep_job.h, strip[prep_buf]))
    {
      flushing = false;
      prep_ready = false;
      displayed_valid = false;
      console_report("TFT UI: refresh failed");
      return;
    }

    if (!prep_job.interlaced_row)
    {
      const unsigned first = prep_job.x;
      const unsigned end = (unsigned)prep_job.x + prep_job.w;
      for (unsigned x = first; x < end; ++x)
      {
        const unsigned index = prep_job.tile_offset + x;
        displayed[index] = (uint8_t)((displayed[index] & ~prep_job.mask) | (canvas[index] & prep_job.mask));
      }
      for (unsigned y = prep_job.y; y < (unsigned)prep_job.y + prep_job.h; y += COLOR_CELL_ROWS)
      {
        const unsigned color_offset = (y / COLOR_CELL_ROWS) * COLOR_COLUMNS;
        memcpy(displayed_colors + color_offset + prep_job.first_cell,
               colors + color_offset + prep_job.first_cell,
               prep_job.end_cell - prep_job.first_cell);
      }
      content_written |= (!in_astra || astra_is_in_user_item()) ? (prep_job.y >= HEADER_LINE || first < 160U) : true;
    }

    prep_ready = false;
    prep_buf ^= 1U;
  }

  /* 2. While DMA runs in the background, pre-render the next dirty strip into the alternate buffer. */
  if (!prep_ready)
  {
    if (prepare_next_strip())
    {
      /* On synchronous/fast paths where DMA already finished, immediately submit once more on next poll. */
      return;
    }
    if (!tft_dma_busy())
    {
      if (interlaced_active())
      {
        benchmark_field_odd = !benchmark_field_odd;
        ++updated_frames;
      }
      else
      {
        displayed_valid = true;
        if (content_written) ++updated_frames;
      }
      flushing = false;
    }
  }
}

/* ---------- Drawing Helpers for User Pages & Standby ---------- */

static void draw_right_str(int16_t right, int16_t y, const char *str)
{
  const int16_t w = oled_get_str_width(str);
  oled_draw_str((int16_t)(right > w ? right - w : 0), y, str);
}

static void draw_page_header_ex(const char *title, const char *right_text, astra_tone_t tone)
{
  astra_driver_set_accent(0, 0, LCD_WIDTH, HEADER_LINE + 1, tone);
  oled_set_draw_color(1);
  astra_set_font(ASTRA_FONT_TITLE);
  oled_draw_str(MARGIN, 18, title);
  if (right_text != NULL && right_text[0] != '\0')
  {
    astra_set_font(ASTRA_FONT_BODY);
    const int16_t rw = oled_get_str_width(right_text);
    const int16_t rx = (int16_t)(LCD_WIDTH - MARGIN - rw);
    astra_driver_set_accent((int16_t)(rx - 2), 0, (int16_t)(rw + 8), HEADER_LINE, ASTRA_TONE_SLATE);
    oled_draw_str(rx, 17, right_text);
  }
  oled_draw_H_line(MARGIN, HEADER_LINE, LCD_WIDTH - 2 * MARGIN);
}

static void draw_page_footer(const char *left, const char *right)
{
  astra_driver_set_accent(0, FOOTER_LINE, LCD_WIDTH, LCD_HEIGHT - FOOTER_LINE, ASTRA_TONE_SLATE);
  oled_set_draw_color(1);
  astra_set_font(ASTRA_FONT_BODY);
  oled_draw_H_line(MARGIN, FOOTER_LINE, LCD_WIDTH - 2 * MARGIN);
  if (left != NULL && left[0] != '\0') oled_draw_str(MARGIN, 131, left);
  if (right != NULL && right[0] != '\0') draw_right_str(LCD_WIDTH - MARGIN, 131, right);
}

static void draw_status_row(int16_t y, const char *label, const char *value, astra_tone_t tone)
{
  astra_set_font(ASTRA_FONT_BODY);
  oled_set_draw_color(1);
  oled_draw_str(MARGIN, y, label);
  astra_driver_set_accent(108, (int16_t)(y - 13), LCD_WIDTH - 108, 16, tone);
  draw_right_str(LCD_WIDTH - MARGIN, y, value);
}

static void draw_page_header_roll(const char *title, astra_roll_t *roll, const char *right_text,
                                  int32_t key, astra_tone_t tone)
{
  astra_driver_set_accent(0, 0, LCD_WIDTH, HEADER_LINE + 1, tone);
  oled_set_draw_color(1);
  astra_set_font(ASTRA_FONT_TITLE);
  oled_draw_str(MARGIN, 18, title);
  if (roll != NULL && right_text != NULL && right_text[0] != '\0')
  {
    astra_set_font(ASTRA_FONT_BODY);
    (void)astra_roll_step(roll, right_text, key);
    const int16_t rw = oled_get_str_width(right_text);
    const int16_t rx = (int16_t)(LCD_WIDTH - MARGIN - rw);
    astra_driver_set_accent((int16_t)(rx - 2), 0, (int16_t)(rw + 8), HEADER_LINE, ASTRA_TONE_SLATE);
    astra_roll_draw_right(roll, (int16_t)(LCD_WIDTH - MARGIN), 17, 0, 0, LCD_WIDTH, HEADER_LINE - 1);
    u8g2_SetMaxClipWindow(&astra_u8g2);
  }
  oled_draw_H_line(MARGIN, HEADER_LINE, LCD_WIDTH - 2 * MARGIN);
}

static void draw_status_row_roll(int16_t y, const char *label, astra_roll_t *roll,
                                 const char *value, int32_t key, astra_tone_t tone)
{
  astra_set_font(ASTRA_FONT_BODY);
  oled_set_draw_color(1);
  oled_draw_str(MARGIN, y, label);
  astra_driver_set_accent(108, (int16_t)(y - 13), LCD_WIDTH - 108, 16, tone);
  (void)astra_roll_step(roll, value, key);
  astra_roll_draw_right(roll, (int16_t)(LCD_WIDTH - MARGIN), y, 0, (int16_t)(y - 16), LCD_WIDTH, (int16_t)(y + 4));
  u8g2_SetMaxClipWindow(&astra_u8g2);
}

static void draw_status_row_prefix_roll(int16_t y, const char *label, const char *prefix,
                                        astra_roll_t *roll, const char *num_text, int32_t key, astra_tone_t tone)
{
  astra_set_font(ASTRA_FONT_BODY);
  oled_set_draw_color(1);
  oled_draw_str(MARGIN, y, label);
  astra_driver_set_accent(108, (int16_t)(y - 13), LCD_WIDTH - 108, 16, tone);
  (void)astra_roll_step(roll, num_text, key);
  const int16_t nw = oled_get_str_width(num_text);
  const int16_t right_x = (int16_t)(LCD_WIDTH - MARGIN);
  if (prefix != NULL && prefix[0] != '\0')
  {
    const int16_t pw = oled_get_str_width(prefix);
    oled_draw_str((int16_t)(right_x - nw - pw), y, prefix);
  }
  astra_roll_draw_right(roll, right_x, y, 0, (int16_t)(y - 16), LCD_WIDTH, (int16_t)(y + 4));
  u8g2_SetMaxClipWindow(&astra_u8g2);
}

/* ---------- Peripheral Bound Values & Badges ---------- */

static const uint32_t pwm_freqs[] = {100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000};
enum { PWM_FREQ_COUNT = (int)(sizeof(pwm_freqs) / sizeof(pwm_freqs[0])) };

static bool ui_pwm_on;
static bool ui_key_sound;
static int16_t ui_pwm_freq_idx;
static int16_t ui_pwm_duty;
static int16_t ui_buzzer_custom_hz;
static int16_t ui_buzzer_volume;
static int16_t ui_boot_sound;
static int16_t ui_auto_standby;
static int16_t ui_language;
static int16_t ui_rgb_color;
static int16_t ui_rgb_brightness;

static astra_list_item_t *item_rgb_menu;
static astra_list_item_t *item_rgb_color;
static astra_list_item_t *item_tone_note;
static astra_list_item_t *item_tone_custom;
static astra_list_item_t *item_flash_menu;
static char badge_flash[16];

static uint8_t sys_page;   /* 0 = System Info, 1 = Task Top */
static uint8_t about_page; /* 0 = Identity/SN, 1 = Silicon UID Trace */
static uint32_t last_activity_at;
static bool auto_standby_active;

#define TR(zh, en) (device_use_chinese() ? (zh) : (en))

typedef struct
{
  astra_list_item_t *item;
  const char *zh;
  const char *en;
} ui_label_t;

enum { UI_LABEL_MAX = 64 };
static ui_label_t ui_labels[UI_LABEL_MAX];
static unsigned ui_label_count;
static int8_t applied_lang = -1;

static void reg_label(astra_list_item_t *item, const char *zh, const char *en)
{
  if (item == NULL || ui_label_count >= UI_LABEL_MAX) return;
  ui_labels[ui_label_count].item = item;
  ui_labels[ui_label_count].zh = zh;
  ui_labels[ui_label_count].en = en;
  ++ui_label_count;
}

static void sync_ui_language(void)
{
  const int8_t zh = device_use_chinese() ? 1 : 0;
  if (zh == applied_lang) return;
  applied_lang = zh;
  for (unsigned i = 0; i < ui_label_count; ++i)
  {
    ui_labels[i].item->content = zh ? ui_labels[i].zh : ui_labels[i].en;
  }
}

static const char *tr_rgb_name(unsigned idx)
{
  static const char *const zh[4] = { "红", "绿", "蓝", "关" };
  if (device_use_chinese() && idx < 4U) return zh[idx];
  return device_rgb_name(idx);
}

static const char *tr_boot_name(unsigned idx)
{
  static const char *const zh[DEVICE_BOOT_SOUND_COUNT] = {
    "关闭", "大疆", "三和弦", "叮咚", "星辰", "电调"
  };
  if (device_use_chinese() && idx < DEVICE_BOOT_SOUND_COUNT) return zh[idx];
  return device_boot_sound_name(idx);
}

static const char *tr_standby_name(unsigned idx)
{
  if (device_use_chinese() && idx == DEVICE_STANDBY_OFF) return "关闭";
  return device_auto_standby_name(idx);
}

static bool ui_uart_en[UART_PORT_COUNT];
static int16_t ui_uart_baud_idx[UART_PORT_COUNT];
static int16_t ui_uart_fmt_idx[UART_PORT_COUNT];

static char badge_pwm[16];
static char badge_tone[20];
static char badge_note[12];
static char badge_rgb[16];
static char badge_adc[16];
static char badge_uart_state[UART_PORT_COUNT][16];

static bool demo_switch_val = true;
static int16_t demo_slider_val = 50;
static unsigned demo_info_idx;
static unsigned demo_popup_idx;

static unsigned active_uart_port;
static uint16_t adc_history[ADC_HISTORY_LEN];
static unsigned adc_hist_head;
static unsigned adc_hist_count;
static uint32_t adc_last_recorded_at;
static bool adc_hold;
static bool adc_auto_scale;

static unsigned display_test_mode;
static uint32_t input_cnt_next;
static uint32_t input_cnt_prev;
static uint32_t input_cnt_press;

/* Mechanical odometer roll states for Standby dashboard & all live user pages */
static astra_roll_t roll_stby_adc_mv;
static astra_roll_t roll_stby_adc_pct;
static astra_roll_t roll_stby_pwm_val;
static astra_roll_t roll_stby_pwm_hz;
static astra_roll_t roll_stby_rgb_pct;
static astra_roll_t roll_stby_uptime;
static uint16_t stby_shown_mv;
static bool stby_mv_valid;

static astra_roll_t roll_adc_mv;
static astra_roll_t roll_adc_range;
static uint16_t adc_shown_mv;
static bool adc_shown_valid;

static astra_roll_t roll_uart_rx;
static astra_roll_t roll_uart_tx;
static astra_roll_t roll_uart_last;
static astra_roll_t roll_disp_fps;
static astra_roll_t roll_in_next;
static astra_roll_t roll_in_prev;
static astra_roll_t roll_in_press;
static astra_roll_t roll_flash_ms;
static astra_roll_t roll_sys_up;
static astra_roll_t roll_sys_err;
static astra_roll_t roll_sys_nvm;
static astra_roll_t roll_top_max[4];
static astra_roll_t roll_top_cpu[4];

static void reset_standby_rolls(void)
{
  memset(&roll_stby_adc_mv, 0, sizeof(roll_stby_adc_mv));
  memset(&roll_stby_adc_pct, 0, sizeof(roll_stby_adc_pct));
  memset(&roll_stby_pwm_val, 0, sizeof(roll_stby_pwm_val));
  memset(&roll_stby_pwm_hz, 0, sizeof(roll_stby_pwm_hz));
  memset(&roll_stby_rgb_pct, 0, sizeof(roll_stby_rgb_pct));
  memset(&roll_stby_uptime, 0, sizeof(roll_stby_uptime));
  stby_mv_valid = false;
}

static void (*active_user_input)(ui_event_t event);

static unsigned find_baud_index(uint32_t rate)
{
  for (unsigned i = 0; i < UART_BAUD_COUNT; ++i)
    if (uart_bauds[i] == rate) return i;
  return 0U;
}

static unsigned find_pwm_freq_index(uint32_t freq_hz)
{
  for (unsigned i = 0; i < PWM_FREQ_COUNT; ++i)
    if (pwm_freqs[i] == freq_hz) return i;
  return 3U; /* 1000 Hz */
}

static void fmt_percent(int16_t v, char *buf, size_t size)
{
  snprintf(buf, size, "%d%%", (int)v);
}

static void fmt_pwm_freq(int16_t idx, char *buf, size_t size)
{
  const unsigned i = (idx >= 0 && idx < PWM_FREQ_COUNT) ? (unsigned)idx : 3U;
  const uint32_t hz = pwm_freqs[i];
  if (hz >= 1000U)
    snprintf(buf, size, "%lukHz", (unsigned long)(hz / 1000U));
  else
    snprintf(buf, size, "%luHz", (unsigned long)hz);
}

static void fmt_hz(int16_t hz, char *buf, size_t size)
{
  snprintf(buf, size, "%dHz", (int)hz);
}

static void fmt_boot_sound(int16_t idx, char *buf, size_t size)
{
  snprintf(buf, size, "%s", tr_boot_name(idx >= 0 ? (unsigned)idx : 0U));
}

static void fmt_auto_standby(int16_t idx, char *buf, size_t size)
{
  snprintf(buf, size, "%s", tr_standby_name(idx >= 0 ? (unsigned)idx : 0U));
}

static void fmt_language(int16_t idx, char *buf, size_t size)
{
  if (idx == DEVICE_LANG_ZH)
    snprintf(buf, size, "%s", ext_font_ready() ? "中文" : "ZH(NoFont)");
  else
    snprintf(buf, size, "English");
}

static void fmt_rgb_color(int16_t idx, char *buf, size_t size)
{
  snprintf(buf, size, "%s", tr_rgb_name(idx >= 0 ? (unsigned)idx : 0U));
}

static void fmt_uart_baud(int16_t idx, char *buf, size_t size)
{
  const unsigned i = (idx >= 0 && idx < UART_BAUD_COUNT) ? (unsigned)idx : 4U;
  snprintf(buf, size, "%lu", (unsigned long)uart_bauds[i]);
}

static void fmt_uart_format(int16_t idx, char *buf, size_t size)
{
  const unsigned i = (idx >= 0 && idx < UART_FORMAT_COUNT) ? (unsigned)idx : 0U;
  snprintf(buf, size, "%s", uart_formats[i]);
}

static void refresh_dynamic_badges(void)
{
  sync_ui_language();
  const device_state_t *s = device_state();
  snprintf(badge_pwm, sizeof(badge_pwm), "%s", s->pwm_on ? TR("开", "ON") : TR("关", "OFF"));
  snprintf(badge_note, sizeof(badge_note), "%s", device_buzzer_notes[s->buzzer_note].name);
  if (s->buzzer_tone == DEVICE_BUZZER_TONE_NOTE)
    snprintf(badge_tone, sizeof(badge_tone), "%s", device_buzzer_notes[s->buzzer_note].name);
  else if (s->buzzer_tone == DEVICE_BUZZER_TONE_CUSTOM)
    snprintf(badge_tone, sizeof(badge_tone), "%uHz", (unsigned)s->buzzer_custom_hz);
  else
    snprintf(badge_tone, sizeof(badge_tone), "%s", device_buzzer_tones[s->buzzer_tone].name);
  snprintf(badge_rgb, sizeof(badge_rgb), "%s", s->rgb_ready ? tr_rgb_name(s->rgb_index) : "N/A");
  const astra_tone_t rgb_t = s->rgb_ready ? rgb_index_tone(s->rgb_index) : ASTRA_TONE_SLATE;
  astra_item_set_badge_tone(item_rgb_menu, rgb_t);
  astra_item_set_badge_tone(item_rgb_color, rgb_t);
  astra_item_set_active(item_tone_note, s->buzzer_tone == DEVICE_BUZZER_TONE_NOTE);
  astra_item_set_active(item_tone_custom, s->buzzer_tone == DEVICE_BUZZER_TONE_CUSTOM);
  const ext_flash_info_t *fl = ext_flash_info();
  if (fl->detected)
  {
    snprintf(badge_flash, sizeof(badge_flash), "%luMB", (unsigned long)(fl->capacity_bytes >> 20U));
    astra_item_set_badge_tone(item_flash_menu, ASTRA_TONE_MINT);
  }
  else
  {
    snprintf(badge_flash, sizeof(badge_flash), "N/A");
    astra_item_set_badge_tone(item_flash_menu, ASTRA_TONE_ROSE);
  }
  if (s->adc_valid)
    snprintf(badge_adc, sizeof(badge_adc), "%umV", (unsigned)s->adc_mv);
  else
    snprintf(badge_adc, sizeof(badge_adc), "--");

  for (unsigned p = 0; p < UART_PORT_COUNT; ++p)
  {
    const uart_port_status_t u = uart_debug_status(p);
    ui_uart_en[p] = u.enabled;
    snprintf(badge_uart_state[p], sizeof(badge_uart_state[p]), "%s",
             uart_ports[p].monitor ? TR("监控", "MON") : (u.enabled ? TR("开", "ON") : TR("关", "OFF")));
  }
}

/* ---------- Peripheral Item Callbacks ---------- */

static void cb_pwm_sync(void)
{
  ui_pwm_on = device_state()->pwm_on;
}

static void cb_pwm_toggle(void)
{
  if (device_execute(ui_pwm_on ? DEVICE_PWM_ON : DEVICE_PWM_OFF))
  {
    (void)device_save_settings();
    astra_push_info_bar(ui_pwm_on ? TR("PWM 已开启", "PWM: ON") : TR("PWM 已关闭", "PWM: OFF"), 950);
  }
  else
  {
    astra_push_pop_up(TR("PWM 不可用", "PWM Unavailable"), 1200);
  }
  ui_pwm_on = device_state()->pwm_on;
}

static void cb_pwm_freq_sync(void)
{
  ui_pwm_freq_idx = (int16_t)find_pwm_freq_index(device_state()->pwm_freq_hz);
}

static void cb_pwm_freq_change(void)
{
  if (ui_pwm_freq_idx >= 0 && ui_pwm_freq_idx < PWM_FREQ_COUNT)
    (void)device_set_pwm_freq(pwm_freqs[ui_pwm_freq_idx]);
}

static void cb_pwm_freq_cancel(void)
{
  device_set_silent_restore(true);
  cb_pwm_freq_change();
  device_set_silent_restore(false);
}

static void cb_pwm_freq_confirm(void)
{
  cb_pwm_freq_change();
  (void)device_save_settings();
  char freq_str[16];
  char msg[36];
  fmt_pwm_freq(ui_pwm_freq_idx, freq_str, sizeof(freq_str));
  snprintf(msg, sizeof(msg), "%s %s", TR("PWM 频率", "PWM Hz:"), freq_str);
  astra_push_info_bar(msg, 1000);
}

static void cb_pwm_duty_sync(void)
{
  ui_pwm_duty = (int16_t)device_state()->pwm_duty;
}

static void cb_pwm_duty_change(void)
{
  (void)device_set_pwm_duty((uint8_t)ui_pwm_duty);
}

static void cb_pwm_duty_cancel(void)
{
  device_set_silent_restore(true);
  cb_pwm_duty_change();
  device_set_silent_restore(false);
}

static void cb_pwm_duty_confirm(void)
{
  (void)device_set_pwm_duty((uint8_t)ui_pwm_duty);
  (void)device_save_settings();
  char msg[36];
  snprintf(msg, sizeof(msg), "%s %d%%", TR("PWM 占空比", "PWM Duty:"), (int)ui_pwm_duty);
  astra_push_info_bar(msg, 1000);
}

static void cb_beep_play(void)
{
  const device_state_t *s = device_state();
  const uint16_t hz = device_buzzer_frequency_hz();
  char msg[40];
  if (device_execute(DEVICE_BEEP))
  {
    if (s->buzzer_tone == DEVICE_BUZZER_TONE_NOTE)
      snprintf(msg, sizeof(msg), "%s %s %uHz", TR("试听", "Beep"), device_buzzer_notes[s->buzzer_note].name, (unsigned)hz);
    else if (s->buzzer_tone == DEVICE_BUZZER_TONE_CUSTOM)
      snprintf(msg, sizeof(msg), "%s %uHz", TR("试听", "Beep"), (unsigned)hz);
    else
      snprintf(msg, sizeof(msg), "%s %s %uHz", TR("试听", "Beep"), device_buzzer_tones[s->buzzer_tone].name, (unsigned)hz);
    astra_push_info_bar(msg, 950);
  }
  else
  {
    astra_push_pop_up(TR("蜂鸣器不可用", "Buzzer Unavailable"), 1100);
  }
}

static void cb_buzzer_hz_sync(void)
{
  ui_buzzer_custom_hz = (int16_t)device_state()->buzzer_custom_hz;
}

static void cb_buzzer_hz_change(void)
{
  if (ui_buzzer_custom_hz >= DEVICE_BUZZER_HZ_MIN && ui_buzzer_custom_hz <= DEVICE_BUZZER_HZ_MAX)
  {
    (void)device_set_buzzer_custom_hz((uint16_t)ui_buzzer_custom_hz);
  }
}

static void cb_buzzer_hz_cancel(void)
{
  device_set_silent_restore(true);
  cb_buzzer_hz_change();
  device_set_silent_restore(false);
}

static void cb_buzzer_hz_confirm(void)
{
  cb_buzzer_hz_change();
  (void)device_save_settings();
  (void)device_execute(DEVICE_BEEP);
  char msg[36];
  snprintf(msg, sizeof(msg), "%s %dHz", TR("蜂鸣频率", "Buzzer:"), (int)ui_buzzer_custom_hz);
  astra_push_info_bar(msg, 1000);
}

static void cb_buzzer_vol_sync(void)
{
  ui_buzzer_volume = (int16_t)device_state()->buzzer_volume;
}

static void cb_buzzer_vol_change(void)
{
  (void)device_set_buzzer_volume((uint8_t)ui_buzzer_volume);
}

static void cb_buzzer_vol_cancel(void)
{
  device_set_silent_restore(true);
  cb_buzzer_vol_change();
  device_set_silent_restore(false);
}

static void cb_buzzer_vol_confirm(void)
{
  (void)device_set_buzzer_volume((uint8_t)ui_buzzer_volume);
  (void)device_save_settings();
  char msg[36];
  snprintf(msg, sizeof(msg), "%s %d%%", TR("音量", "Volume:"), (int)ui_buzzer_volume);
  astra_push_info_bar(msg, 1000);
}

static void cb_boot_sound_sync(void)
{
  ui_boot_sound = (int16_t)device_state()->boot_sound;
}

static void cb_boot_sound_change(void)
{
  if (ui_boot_sound >= 0 && ui_boot_sound < DEVICE_BOOT_SOUND_COUNT)
  {
    (void)device_set_boot_sound((unsigned)ui_boot_sound);
    (void)device_play_boot_sound();
  }
}

static void cb_boot_sound_cancel(void)
{
  if (ui_boot_sound >= 0 && ui_boot_sound < DEVICE_BOOT_SOUND_COUNT)
  {
    device_set_silent_restore(true);
    (void)device_set_boot_sound((unsigned)ui_boot_sound);
    device_set_silent_restore(false);
  }
}

static void cb_boot_sound_confirm(void)
{
  if (ui_boot_sound >= 0 && ui_boot_sound < DEVICE_BOOT_SOUND_COUNT)
  {
    (void)device_set_boot_sound((unsigned)ui_boot_sound);
    (void)device_save_settings();
    char msg[36];
    snprintf(msg, sizeof(msg), "%s %s", TR("开机音效", "Boot:"), tr_boot_name((unsigned)ui_boot_sound));
    astra_push_info_bar(msg, 1000);
  }
}

static void cb_key_sound_sync(void)
{
  ui_key_sound = device_state()->key_sound;
}

static void cb_key_sound_toggle(void)
{
  if (device_set_key_sound(ui_key_sound))
  {
    (void)device_save_settings();
    astra_push_info_bar(ui_key_sound ? TR("按键音 已开启", "Key Sound: ON") : TR("按键音 已关闭", "Key Sound: OFF"), 950);
  }
  ui_key_sound = device_state()->key_sound;
}

static void cb_rgb_color_sync(void)
{
  ui_rgb_color = (int16_t)device_state()->rgb_index;
}

static void cb_rgb_color_change(void)
{
  if (ui_rgb_color >= 0)
    (void)device_set_rgb_color((unsigned)ui_rgb_color);
}

static void cb_rgb_color_cancel(void)
{
  device_set_silent_restore(true);
  cb_rgb_color_change();
  device_set_silent_restore(false);
}

static void cb_rgb_color_confirm(void)
{
  cb_rgb_color_change();
  (void)device_save_settings();
  char msg[32];
  snprintf(msg, sizeof(msg), "RGB %s", tr_rgb_name(device_state()->rgb_index));
  astra_push_info_bar(msg, 1000);
}

static void cb_rgb_bright_sync(void)
{
  ui_rgb_brightness = (int16_t)device_state()->rgb_brightness;
}

static void cb_rgb_bright_change(void)
{
  (void)device_set_rgb_brightness((uint8_t)ui_rgb_brightness);
}

static void cb_rgb_bright_cancel(void)
{
  device_set_silent_restore(true);
  cb_rgb_bright_change();
  device_set_silent_restore(false);
}

static void cb_rgb_bright_confirm(void)
{
  (void)device_set_rgb_brightness((uint8_t)ui_rgb_brightness);
  (void)device_save_settings();
  char msg[36];
  snprintf(msg, sizeof(msg), "%s %d%%", TR("RGB 亮度", "RGB Bright:"), (int)ui_rgb_brightness);
  astra_push_info_bar(msg, 1000);
}

/* ---------- UART Callbacks (Ports 0=USART1, 2=UART4, 3=UART5) ---------- */

static void uart_sync_port(unsigned p)
{
  const uart_port_status_t u = uart_debug_status(p);
  ui_uart_en[p] = u.enabled;
  ui_uart_baud_idx[p] = (int16_t)find_baud_index(u.baud);
  ui_uart_fmt_idx[p] = (int16_t)u.format;
}

static void uart_enable_port(unsigned p)
{
  char msg[36];
  if (uart_debug_enable(p, ui_uart_en[p]))
  {
    (void)device_save_settings();
    snprintf(msg, sizeof(msg), "%s %s", uart_ports[p].name, ui_uart_en[p] ? TR("已开启", "ON") : TR("已关闭", "OFF"));
    astra_push_info_bar(msg, 950);
  }
  else
  {
    snprintf(msg, sizeof(msg), "%s %s", uart_ports[p].name, TR("正忙", "Busy"));
    astra_push_pop_up(msg, 1100);
  }
  refresh_dynamic_badges();
}

static void uart_apply_baud(unsigned p)
{
  const uart_port_status_t u = uart_debug_status(p);
  const unsigned idx = (ui_uart_baud_idx[p] >= 0 && ui_uart_baud_idx[p] < UART_BAUD_COUNT)
                         ? (unsigned)ui_uart_baud_idx[p] : 4U;
  char msg[36];
  if (uart_debug_set_format(p, idx, u.format))
  {
    (void)device_save_settings();
    snprintf(msg, sizeof(msg), "%s %lu", uart_ports[p].name, (unsigned long)uart_bauds[idx]);
    astra_push_info_bar(msg, 1000);
  }
  else
  {
    snprintf(msg, sizeof(msg), "%s %s", uart_ports[p].name, TR("正忙", "Busy"));
    astra_push_pop_up(msg, 1100);
  }
  uart_sync_port(p);
}

static void uart_apply_format(unsigned p)
{
  const uart_port_status_t u = uart_debug_status(p);
  const unsigned idx = (ui_uart_fmt_idx[p] >= 0 && ui_uart_fmt_idx[p] < UART_FORMAT_COUNT)
                         ? (unsigned)ui_uart_fmt_idx[p] : 0U;
  char msg[36];
  if (uart_debug_set_format(p, find_baud_index(u.baud), idx))
  {
    (void)device_save_settings();
    snprintf(msg, sizeof(msg), "%s %s", uart_ports[p].name, uart_formats[idx]);
    astra_push_info_bar(msg, 1000);
  }
  else
  {
    snprintf(msg, sizeof(msg), "%s %s", uart_ports[p].name, TR("正忙", "Busy"));
    astra_push_pop_up(msg, 1100);
  }
  uart_sync_port(p);
}

static void uart_send_test(unsigned p)
{
  char msg[36];
  if (uart_debug_test_tx(p))
  {
    snprintf(msg, sizeof(msg), "%s %s", uart_ports[p].name, TR("已发送测试帧", "TX Sent!"));
    astra_push_info_bar(msg, 950);
  }
  else
  {
    snprintf(msg, sizeof(msg), "%s %s", uart_ports[p].name, TR("未开启或忙", "Off or Busy"));
    astra_push_pop_up(msg, 1100);
  }
}

static void cb_u0_sync(void) { uart_sync_port(0); }
static void cb_u0_en(void)   { uart_enable_port(0); }
static void cb_u0_baud(void) { uart_apply_baud(0); }
static void cb_u0_fmt(void)  { uart_apply_format(0); }
static void cb_u0_tx(void)   { uart_send_test(0); }

static void cb_u2_sync(void) { uart_sync_port(2); }
static void cb_u2_en(void)   { uart_enable_port(2); }
static void cb_u2_baud(void) { uart_apply_baud(2); }
static void cb_u2_fmt(void)  { uart_apply_format(2); }
static void cb_u2_tx(void)   { uart_send_test(2); }

static void cb_u3_sync(void) { uart_sync_port(3); }
static void cb_u3_en(void)   { uart_enable_port(3); }
static void cb_u3_baud(void) { uart_apply_baud(3); }
static void cb_u3_fmt(void)  { uart_apply_format(3); }
static void cb_u3_tx(void)   { uart_send_test(3); }

/* ---------- TFT & Widget Demo Callbacks ---------- */

static void cb_tft_pattern(void)
{
  if (device_execute(DEVICE_TFT_PATTERN))
    astra_push_info_bar("TFT Color Pattern", 1000);
  else
    astra_push_pop_up("TFT Busy", 1000);
}

static void cb_demo_info_bar(void)
{
  static const char *const msgs[] = {
    "Info Bar: 144 MHz OK",
    "SPI1 TFT @ 48 MHz",
    "Short & Smooth Toast",
    "STM32C5 NEKOLAB!"
  };
  astra_push_info_bar(msgs[demo_info_idx], 1500);
  demo_info_idx = (demo_info_idx + 1U) % (sizeof(msgs) / sizeof(msgs[0]));
}

static void cb_demo_popup(void)
{
  static const char *const msgs[] = {
    "Pop-Up: Saved!",
    "Astra Lite Pop-Up",
    "Auto-Resizing Card!",
    "Center Alert Demo"
  };
  astra_push_pop_up(msgs[demo_popup_idx], 1500);
  demo_popup_idx = (demo_popup_idx + 1U) % (sizeof(msgs) / sizeof(msgs[0]));
}

static void cb_demo_switch(void)
{
  astra_push_info_bar(demo_switch_val ? "Demo Switch: ON" : "Demo Switch: OFF", 1000);
}

static void cb_demo_slider_confirm(void)
{
  char msg[32];
  snprintf(msg, sizeof(msg), "Slider Saved: %d", (int)demo_slider_val);
  astra_push_pop_up(msg, 1200);
}

static void cb_demo_dialog_done(int choice)
{
  if (choice == 1)
    astra_push_pop_up(TR("已确认执行", "Confirmed!"), 1100);
  else
    astra_push_info_bar(TR("已取消", "Canceled"), 900);
}

static void cb_demo_dialog(void)
{
  astra_push_dialog(TR("确认弹窗", "Confirm Dialog"),
                    TR("旋转切按钮 按下确认", "Turn & click to pick"),
                    TR("取消", "Cancel"), TR("确认", "OK"),
                    0, cb_demo_dialog_done);
}

static void cb_enter_standby(void)
{
  in_astra = false;
  auto_standby_active = false;
  reset_standby_rolls();
  astra_push_info_bar(TR("待机仪表盘", "Standby Dashboard"), 1000);
}

static void cb_auto_standby_sync(void)
{
  ui_auto_standby = (int16_t)device_state()->auto_standby;
}

static void cb_auto_standby_confirm(void)
{
  if (ui_auto_standby >= 0 && ui_auto_standby < DEVICE_STANDBY_COUNT)
  {
    (void)device_set_auto_standby((unsigned)ui_auto_standby);
    (void)device_save_settings();
    char msg[32];
    snprintf(msg, sizeof(msg), "%s %s", TR("自动待机", "Standby:"), tr_standby_name((unsigned)ui_auto_standby));
    astra_push_info_bar(msg, 1000);
  }
}

static void cb_lang_sync(void)
{
  ui_language = (int16_t)device_state()->language;
}

static void cb_lang_confirm(void)
{
  if (ui_language >= 0 && ui_language < DEVICE_LANG_COUNT)
  {
    (void)device_set_language((unsigned)ui_language);
    (void)device_save_settings();
    sync_ui_language();
    astra_push_info_bar(TR("语言: 中文", "Language: EN"), 1000);
  }
}

/* ---------- User Items (Custom Interactive Pages with Curtain Transition) ---------- */

static void adc_record_sample(void)
{
  if (adc_hold) return;
  const device_state_t *s = device_state();
  if (!s->adc_valid || s->adc_sample_at == adc_last_recorded_at) return;
  adc_last_recorded_at = s->adc_sample_at;
  adc_history[adc_hist_head] = s->adc_mv;
  adc_hist_head = (adc_hist_head + 1U) % ADC_HISTORY_LEN;
  if (adc_hist_count < ADC_HISTORY_LEN) ++adc_hist_count;
}

static void fmt_scope_tick(uint32_t mv, uint32_t span_mv, char *buf, size_t size)
{
  if (span_mv <= 400U)
  {
    snprintf(buf, size, "%lu", (unsigned long)mv);
  }
  else if (mv == 0U)
  {
    snprintf(buf, size, "0V");
  }
  else
  {
    const uint32_t tenths = (mv + 50U) / 100U;
    snprintf(buf, size, "%lu.%luV", (unsigned long)(tenths / 10U), (unsigned long)(tenths % 10U));
  }
}

static void user_adc_input(ui_event_t event)
{
  if (event == UI_NEXT || event == UI_PREVIOUS)
  {
    adc_auto_scale = !adc_auto_scale;
    astra_push_info_bar(adc_auto_scale ? TR("量程: AUTO 自动缩放", "Scale: AUTO")
                                       : TR("量程: 0-3.3V 全量程", "Scale: 0-3.3V"), 900);
    return;
  }
  if (event == UI_ENTER)
  {
    adc_hold = !adc_hold;
    if (!adc_hold)
    {
      if (device_execute(DEVICE_ADC_READ)) adc_record_sample();
      astra_push_info_bar(TR("ADC 实时采样 (LIVE)", "ADC LIVE"), 850);
    }
    else
    {
      astra_push_info_bar(TR("ADC 波形冻屏 (HOLD)", "ADC HOLD"), 950);
    }
  }
}

static void user_adc_init(void)
{
  active_user_input = user_adc_input;
  adc_hold = false;
  adc_auto_scale = false;
  memset(&roll_adc_mv, 0, sizeof(roll_adc_mv));
  memset(&roll_adc_range, 0, sizeof(roll_adc_range));
  adc_shown_valid = false;
  adc_record_sample();
}

static void user_adc_loop(void)
{
  adc_record_sample();
  const device_state_t *s = device_state();
  const uint32_t vref_mv = (s->adc_vdda_mv >= 2400U && s->adc_vdda_mv <= 3600U) ? s->adc_vdda_mv : 3300U;
  char mv_buf[16];
  char range_buf[20] = "--";
  int32_t range_key = 0;

  /* Top instrument header: left "ADC PA2" (BLUE) or "ADC HOLD" (AMBER), right bold odometer mV */
  astra_driver_set_accent(0, 0, 120, HEADER_LINE + 1, adc_hold ? ASTRA_TONE_AMBER : ASTRA_TONE_BLUE);
  astra_driver_set_accent(120, 0, LCD_WIDTH - 120, HEADER_LINE + 1, adc_hold ? ASTRA_TONE_AMBER : ASTRA_TONE_MINT);
  oled_set_draw_color(1);
  astra_set_font(ASTRA_FONT_TITLE);
  oled_draw_str(MARGIN, 18, adc_hold ? "ADC HOLD" : "ADC PA2");

  if (s->adc_valid)
  {
    if (!adc_hold && (!adc_shown_valid || !roll_adc_mv.active
        || (int32_t)s->adc_mv - (int32_t)adc_shown_mv >= 10
        || (int32_t)adc_shown_mv - (int32_t)s->adc_mv >= 10))
    {
      adc_shown_mv = s->adc_mv;
      adc_shown_valid = true;
    }
    snprintf(mv_buf, sizeof(mv_buf), "%u mV", (unsigned)adc_shown_mv);
    (void)astra_roll_step(&roll_adc_mv, mv_buf, (int32_t)adc_shown_mv);
    astra_roll_draw_right(&roll_adc_mv, (int16_t)(LCD_WIDTH - MARGIN), 18, 112, 0, LCD_WIDTH, HEADER_LINE - 1);
    u8g2_SetMaxClipWindow(&astra_u8g2);
  }
  else
  {
    draw_right_str(LCD_WIDTH - MARGIN, 18, "-- mV");
  }
  oled_draw_H_line(MARGIN, HEADER_LINE, LCD_WIDTH - 2 * MARGIN);

  if (s->adc_valid)
  {
    /* Compute history min/max first so AUTO zoom can scale Y-axis dynamically */
    uint16_t lo = (uint16_t)vref_mv, hi = 0U;
    const unsigned start_idx = (adc_hist_count < ADC_HISTORY_LEN) ? 0U : adc_hist_head;
    for (unsigned i = 0; i < adc_hist_count; ++i)
    {
      const uint16_t mv = adc_history[(start_idx + i) % ADC_HISTORY_LEN];
      if (mv < lo) lo = mv;
      if (mv > hi) hi = mv;
    }

    uint32_t y_min = 0U;
    uint32_t y_max = vref_mv;
    if (adc_auto_scale && adc_hist_count > 0U)
    {
      const uint32_t mid = ((uint32_t)lo + (uint32_t)hi) / 2U;
      uint32_t half = ((uint32_t)(hi - lo) * 3U) / 4U + 40U;
      if (half < 100U) half = 100U;
      y_min = (mid > half) ? (mid - half) : 0U;
      y_max = (mid + half < vref_mv) ? (mid + half) : vref_mv;
      if (y_max <= y_min + 100U)
      {
        if (y_min >= 100U) y_min -= 100U;
        else y_max = y_min + 200U;
      }
    }
    const uint32_t y_span = (y_max > y_min) ? (y_max - y_min) : 1U;

    /* Left Y-axis scale ticks (cols 0..4 = x 0..39, SLATE) */
    char t_top[16], t_mid[16], t_bot[16];
    fmt_scope_tick(y_max, y_span, t_top, sizeof(t_top));
    fmt_scope_tick(y_min + y_span / 2U, y_span, t_mid, sizeof(t_mid));
    fmt_scope_tick(y_min, y_span, t_bot, sizeof(t_bot));
    astra_driver_set_accent(0, 26, 40, 88, adc_auto_scale ? ASTRA_TONE_BLUE : ASTRA_TONE_SLATE);
    astra_set_font(ASTRA_FONT_BODY);
    oled_set_draw_color(1);
    draw_right_str(37, 40, t_top);
    draw_right_str(37, 75, t_mid);
    draw_right_str(37, 111, t_bot);

    /* Full-height 64-point oscilloscope curve chart (cols 5..28 = x 40..231) */
    const int16_t gx = 40;
    const int16_t gy = 29;
    const int16_t gw = 192;
    const int16_t gh = 83;
    astra_driver_set_accent(gx, gy, gw, gh, adc_hold ? ASTRA_TONE_AMBER : ASTRA_TONE_MINT);
    oled_draw_R_frame(gx, gy, gw, gh, 2);

    /* Subtle oscilloscope graticule (25%, 50%, 75% horizontal + vertical ticks) */
    oled_draw_H_dotted_line((int16_t)(gx + 2), (int16_t)(gy + gh / 4), (int16_t)(gw - 4));
    oled_draw_H_dotted_line((int16_t)(gx + 2), (int16_t)(gy + gh / 2), (int16_t)(gw - 4));
    oled_draw_H_dotted_line((int16_t)(gx + 2), (int16_t)(gy + (gh * 3) / 4), (int16_t)(gw - 4));
    for (int16_t vx = (int16_t)(gx + gw / 4); vx < gx + gw - 4; vx = (int16_t)(vx + gw / 4))
    {
      for (int16_t vy = (int16_t)(gy + 4); vy < gy + gh - 3; vy = (int16_t)(vy + 4))
        oled_draw_pixel(vx, vy);
    }

    if (adc_hist_count > 0U)
    {
      int16_t prev_x = 0;
      int16_t prev_y = 0;
      for (unsigned i = 0; i < adc_hist_count; ++i)
      {
        const uint32_t mv = adc_history[(start_idx + i) % ADC_HISTORY_LEN];
        const uint32_t clamped = (mv < y_min) ? y_min : ((mv > y_max) ? y_max : mv);
        const int16_t px = (int16_t)(gx + 3 + (int16_t)(i * (unsigned)(gw - 6) / (ADC_HISTORY_LEN - 1U)));
        int16_t py = (int16_t)(gy + gh - 3 - (int16_t)((clamped - y_min) * (uint32_t)(gh - 6) / y_span));
        if (py < gy + 3) py = (int16_t)(gy + 3);
        if (py > gy + gh - 4) py = (int16_t)(gy + gh - 4);
        if (i > 0U)
        {
          oled_draw_line(prev_x, prev_y, px, py);
          if (prev_y + 1 < gy + gh - 2 && py + 1 < gy + gh - 2)
            oled_draw_line(prev_x, (int16_t)(prev_y + 1), px, (int16_t)(py + 1));
        }
        prev_x = px;
        prev_y = py;
      }
      /* Live head marker dot at newest sample */
      astra_drv_draw_disc(prev_x, prev_y, 2);
      snprintf(range_buf, sizeof(range_buf), "%u-%u mV", (unsigned)lo, (unsigned)hi);
      range_key = (int32_t)hi * 4096 + (int32_t)lo;
    }
  }
  else
  {
    draw_status_row(70, TR("ADC 状态", "ADC Status"), TR("不可用", "Unavailable"), ASTRA_TONE_AMBER);
  }

  /* Footer: left rolling min-max mV range, right live scale + HOLD/LIVE indicator */
  astra_driver_set_accent(0, FOOTER_LINE, 152, LCD_HEIGHT - FOOTER_LINE, ASTRA_TONE_SLATE);
  astra_driver_set_accent(152, FOOTER_LINE, LCD_WIDTH - 152, LCD_HEIGHT - FOOTER_LINE,
                          adc_hold ? ASTRA_TONE_AMBER : (adc_auto_scale ? ASTRA_TONE_BLUE : ASTRA_TONE_SLATE));
  oled_set_draw_color(1);
  astra_set_font(ASTRA_FONT_BODY);
  oled_draw_H_line(MARGIN, FOOTER_LINE, LCD_WIDTH - 2 * MARGIN);
  (void)astra_roll_step(&roll_adc_range, range_buf, range_key);
  astra_roll_draw_left(&roll_adc_range, MARGIN, 131, 0, FOOTER_LINE + 1, 148, LCD_HEIGHT);
  u8g2_SetMaxClipWindow(&astra_u8g2);
  char mode_tag[16];
  snprintf(mode_tag, sizeof(mode_tag), "%s %s", adc_auto_scale ? "AUTO" : "3.3V", adc_hold ? "HOLD" : "LIVE");
  draw_right_str(LCD_WIDTH - MARGIN, 131, mode_tag);
}

static void user_clear_input(void)
{
  active_user_input = NULL;
}

/* ---------- 7-Note Interactive Grand Piano Easter Egg (Do - Si) ---------- */

typedef struct
{
  bool active;
  uint8_t key;
  uint32_t born_at;
} piano_particle_t;

enum { PIANO_PARTICLE_MAX = 6 };
static uint8_t piano_selected;
static astra_spring_t piano_key_spring[DEVICE_BUZZER_NOTE_COUNT];
static uint32_t piano_hit_at[DEVICE_BUZZER_NOTE_COUNT];
static piano_particle_t piano_particles[PIANO_PARTICLE_MAX];
static unsigned piano_particle_rr;
static astra_roll_t roll_piano_hz;

static void draw_pixel_note_glyph(int16_t cx, int16_t cy)
{
  /* Crisp 7x8 pixel eighth-note (♪) */
  oled_draw_box((int16_t)(cx - 2), (int16_t)(cy + 1), 3, 2);
  oled_draw_V_line((int16_t)(cx + 1), (int16_t)(cy - 5), 7);
  oled_draw_H_line((int16_t)(cx + 2), (int16_t)(cy - 5), 2);
  oled_draw_pixel((int16_t)(cx + 3), (int16_t)(cy - 4));
  oled_draw_pixel((int16_t)(cx + 4), (int16_t)(cy - 3));
}

static void piano_strike(uint8_t note)
{
  if (note >= DEVICE_BUZZER_NOTE_COUNT) return;
  piano_selected = note;
  (void)device_set_buzzer_note(note);
  (void)device_execute(DEVICE_BEEP);
  astra_spring_kick(&piano_key_spring[note], 145.0f);
  piano_hit_at[note] = HAL_GetTick();

  piano_particle_t *pt = &piano_particles[piano_particle_rr++ % PIANO_PARTICLE_MAX];
  pt->active = true;
  pt->key = note;
  pt->born_at = piano_hit_at[note];
}

static void user_piano_input(ui_event_t event)
{
  if (event == UI_NEXT)
  {
    piano_strike((uint8_t)((piano_selected + 1U) % DEVICE_BUZZER_NOTE_COUNT));
  }
  else if (event == UI_PREVIOUS)
  {
    piano_strike((uint8_t)((piano_selected + DEVICE_BUZZER_NOTE_COUNT - 1U) % DEVICE_BUZZER_NOTE_COUNT));
  }
  else if (event == UI_ENTER)
  {
    piano_strike(piano_selected);
  }
}

static void user_piano_init(void)
{
  active_user_input = user_piano_input;
  piano_selected = device_state()->buzzer_note;
  if (piano_selected >= DEVICE_BUZZER_NOTE_COUNT) piano_selected = 0U;
  for (unsigned i = 0; i < DEVICE_BUZZER_NOTE_COUNT; ++i)
  {
    astra_spring_init(&piano_key_spring[i], ASTRA_MOTION_BOUNCY, 0.0f, 1.0f);
    piano_hit_at[i] = 0U;
  }
  memset(piano_particles, 0, sizeof(piano_particles));
  memset(&roll_piano_hz, 0, sizeof(roll_piano_hz));
  piano_strike(piano_selected);
}

static void user_piano_exit(void)
{
  active_user_input = NULL;
  (void)device_save_settings();
}

static void user_piano_loop(void)
{
  static const char *const key_labels[DEVICE_BUZZER_NOTE_COUNT] = {
    "Do", "Re", "Mi", "Fa", "So", "La", "Si"
  };
  /* Authentic 2+3 black-key group (C# D#   F# G# A#) with Steinway-style micro-offsets */
  static const uint8_t black_gaps[5] = { 0U, 1U, 3U, 4U, 5U };
  static const int8_t black_offsets[5] = { -2, 2, -2, 0, 2 };

  const uint32_t now = HAL_GetTick();
  const float dt = astra_frame_dt_sec();
  const device_buzzer_tone_t *cur = &device_buzzer_notes[piano_selected];
  char hdr_val[16];

  /* Compact header (y = 0..22): left "七阶钢琴 / PIANO", right note name + rolling Hz */
  astra_driver_set_accent(0, 0, 120, 24, ASTRA_TONE_AMBER);
  astra_driver_set_accent(120, 0, LCD_WIDTH - 120, 24, ASTRA_TONE_MINT);
  oled_set_draw_color(1);
  astra_set_font(ASTRA_FONT_TITLE);
  oled_draw_str(MARGIN, 17, TR("七阶钢琴", "PIANO"));

  snprintf(hdr_val, sizeof(hdr_val), "%uHz", (unsigned)cur->frequency_hz);
  (void)astra_roll_step(&roll_piano_hz, hdr_val, (int32_t)cur->frequency_hz);
  const int16_t hz_w = oled_get_str_width(hdr_val);
  const int16_t right_x = (int16_t)(LCD_WIDTH - MARGIN);
  astra_set_font(ASTRA_FONT_BODY);
  const int16_t name_w = oled_get_str_width(cur->name);
  oled_draw_str((int16_t)(right_x - hz_w - name_w - 5), 17, cur->name);
  astra_set_font(ASTRA_FONT_TITLE);
  astra_roll_draw_right(&roll_piano_hz, right_x, 17, 120, 0, LCD_WIDTH, 21);
  u8g2_SetMaxClipWindow(&astra_u8g2);
  oled_draw_H_line(MARGIN, 22, LCD_WIDTH - 2 * MARGIN);

  /* Floating musical note particles (♪) rising above the keybed (y = 24..35) */
  bool any_particle = false;
  for (unsigned i = 0; i < PIANO_PARTICLE_MAX; ++i)
  {
    piano_particle_t *pt = &piano_particles[i];
    if (!pt->active) continue;
    const uint32_t age = now - pt->born_at;
    if (age >= 640U)
    {
      pt->active = false;
      continue;
    }
    any_particle = true;
    const int16_t rise = (int16_t)((age * 4U) / 640U);
    const int16_t sway = ((age / 160U) & 1U) ? 1 : -1;
    const int16_t nx = (int16_t)(8 + (int16_t)pt->key * 32 + 15 + sway);
    const int16_t ny = (int16_t)(33 - rise);
    astra_driver_set_accent((int16_t)(8 + (int16_t)pt->key * 32), 24, 32, 12,
                            (age < 260U) ? ASTRA_TONE_MINT : ASTRA_TONE_AMBER);
    oled_set_draw_color(1);
    draw_pixel_note_glyph(nx, ny);
  }
  if (any_particle) astra_mark_animating();

  /* Grand-piano keybed geometry (aligned to 8x4 accent color grid for zero bleed):
   * 7 long solid white keys: 30x88 px (32px pitch, 2px black seam, ~3:1 real ratio)
   * 5 short solid black keys: 18x55 px (56% width, 62.5% length of white key) */
  const int16_t kb_x = 8;
  const int16_t kb_y = 40;
  const int16_t key_pitch = 32;
  const int16_t key_w = 30;
  const int16_t key_h = 88;
  const int16_t lip_base = 4;

  /* Crimson velvet fallboard felt rail above the keys (y = 36..38, row 9) */
  astra_driver_set_accent(kb_x, 36, (int16_t)(DEVICE_BUZZER_NOTE_COUNT * key_pitch), 4, ASTRA_TONE_ROSE);
  oled_set_draw_color(1);
  oled_draw_box(kb_x, 36, (int16_t)(DEVICE_BUZZER_NOTE_COUNT * key_pitch - 2), 3);

  /* 7 solid bright white keys with physical downward spring travel & 3D front lip */
  astra_set_font(ASTRA_FONT_BODY);
  for (unsigned i = 0; i < DEVICE_BUZZER_NOTE_COUNT; ++i)
  {
    if (astra_spring_update(&piano_key_spring[i], dt)) astra_mark_animating();
    int16_t dip = (int16_t)(piano_key_spring[i].value + 0.5f);
    if (dip < 0) dip = 0;
    if (dip > 5) dip = 5;

    const bool struck = (piano_hit_at[i] != 0U) && (now - piano_hit_at[i] < 260U);
    if (struck) astra_mark_animating();
    const bool selected = (i == piano_selected);
    const int16_t kx = (int16_t)(kb_x + (int16_t)i * key_pitch);
    const int16_t ky = (int16_t)(kb_y + dip);
    const int16_t lip_h = (dip < lip_base) ? (int16_t)(lip_base - dip) : 0;
    const int16_t face_h = (int16_t)(key_h - lip_base);
    const astra_tone_t face_tone = struck ? ASTRA_TONE_MINT
                                 : (selected ? ASTRA_TONE_BLUE : ASTRA_TONE_TEST_WHITE);

    /* Key top ivory face + cool-slate 3D vertical front lip when resting up */
    astra_driver_set_accent(kx, kb_y, key_pitch, (int16_t)(key_h + 8), face_tone);
    if (lip_h > 0 && !struck)
    {
      const int16_t lip_y = (int16_t)(ky + face_h);
      astra_driver_set_accent(kx, lip_y, key_pitch, 8, ASTRA_TONE_SLATE);
    }

    /* Solid filled key body (sharp top flush to felt, smoothly chamfered bottom) */
    oled_set_draw_color(1);
    oled_draw_box(kx, ky, key_w, (int16_t)(face_h + lip_h - 1));
    oled_draw_H_line((int16_t)(kx + 1), (int16_t)(ky + face_h + lip_h - 1), (int16_t)(key_w - 2));

    /* Subtle 1px dark crease separating top ivory surface from 3D front lip */
    oled_set_draw_color(0);
    if (lip_h > 0)
    {
      oled_draw_H_line(kx, (int16_t)(ky + face_h - 1), key_w);
    }

    /* Crisp dark note label centered in the lower white playing apron */
    const int16_t lw = oled_get_str_width(key_labels[i]);
    oled_draw_str((int16_t)(kx + (key_w - lw) / 2), (int16_t)(ky + face_h - 8), key_labels[i]);
  }

  /* 5 solid pitch-black short sharp keys (C# D#   F# G# A#) layered cleanly on top */
  const int16_t bw = 18;
  const int16_t bh = 55;
  oled_set_draw_color(0);
  for (unsigned b = 0; b < 5U; ++b)
  {
    const int16_t seam_x = (int16_t)(kb_x + (int16_t)(black_gaps[b] + 1U) * key_pitch - 1);
    const int16_t bx = (int16_t)(seam_x - bw / 2 + black_offsets[b]);
    oled_draw_box(bx, kb_y, bw, (int16_t)(bh - 1));
    oled_draw_H_line((int16_t)(bx + 1), (int16_t)(kb_y + bh - 1), (int16_t)(bw - 2));
  }
  oled_set_draw_color(1);
}

/* UART Traffic User Page */
static void user_uart_input(ui_event_t event)
{
  if (event == UI_ENTER && !uart_ports[active_uart_port].monitor)
  {
    uart_send_test(active_uart_port);
  }
}

static void user_uart_init_port(unsigned port)
{
  active_uart_port = port;
  active_user_input = user_uart_input;
  memset(&roll_uart_rx, 0, sizeof(roll_uart_rx));
  memset(&roll_uart_tx, 0, sizeof(roll_uart_tx));
  memset(&roll_uart_last, 0, sizeof(roll_uart_last));
}

static void user_u0_init(void) { user_uart_init_port(0); }
static void user_u1_init(void) { user_uart_init_port(1); }
static void user_u2_init(void) { user_uart_init_port(2); }
static void user_u3_init(void) { user_uart_init_port(3); }

static void user_uart_loop(void)
{
  const uart_port_info_t *info = &uart_ports[active_uart_port];
  const uart_port_status_t u = uart_debug_status(active_uart_port);
  char title[24];
  char val[24];

  snprintf(title, sizeof(title), "%s %s", info->name, info->monitor ? "DBG" : "I/O");
  draw_page_header_ex(title, info->monitor ? TR("监控", "MON") : (u.enabled ? TR("开", "ON") : TR("关", "OFF")), ASTRA_TONE_BLUE);

  snprintf(val, sizeof(val), "%s/%s", info->tx_pin, info->rx_pin);
  draw_status_row(41, "TX/RX", val, ASTRA_TONE_SLATE);

  snprintf(val, sizeof(val), "%lu %s", (unsigned long)u.baud, uart_formats[u.format]);
  draw_status_row(58, info->monitor ? TR("只读", "RO") : (u.enabled ? TR("运行", "Active") : TR("关闭", "Off")),
                  val, (info->monitor || u.enabled) ? ASTRA_TONE_MINT : ASTRA_TONE_AMBER);

  snprintf(val, sizeof(val), "%lu", (unsigned long)u.rx_bytes);
  draw_status_row_roll(75, TR("接收字节", "RX bytes"), &roll_uart_rx, val, (int32_t)u.rx_bytes, ASTRA_TONE_NEUTRAL);

  snprintf(val, sizeof(val), "%lu", (unsigned long)u.tx_bytes);
  draw_status_row_roll(92, TR("发送字节", "TX bytes"), &roll_uart_tx, val, (int32_t)u.tx_bytes, ASTRA_TONE_NEUTRAL);

  if (u.has_rx)
    snprintf(val, sizeof(val), "0x%02X e:%lu", (unsigned)u.last_rx, (unsigned long)u.rx_errors);
  else
    snprintf(val, sizeof(val), "-- e:%lu", (unsigned long)u.rx_errors);
  draw_status_row_roll(109, TR("最近接收", "Last RX"), &roll_uart_last, val,
                       (int32_t)(u.rx_bytes + u.rx_errors), u.rx_errors ? ASTRA_TONE_ROSE : ASTRA_TONE_NEUTRAL);

  draw_page_footer(info->monitor ? TR("只读监控", "Monitor") : TR("按下:发送", "Dial:Send"), TR("返回", "USER:Back"));
}

/* Display Pattern Test User Page */
static const char *const display_mode_names[] = {
  "Solid Red", "Solid Green", "Solid Blue", "Solid White", "Solid Black", "15-Step Gray", "Pixel Grid"
};
enum { DISPLAY_MODE_COUNT = 7 };

static void user_display_input(ui_event_t event)
{
  if (event == UI_NEXT || event == UI_ENTER)
    display_test_mode = (display_test_mode + 1U) % DISPLAY_MODE_COUNT;
  else if (event == UI_PREVIOUS)
    display_test_mode = (display_test_mode + DISPLAY_MODE_COUNT - 1U) % DISPLAY_MODE_COUNT;
  else
    return;
  astra_push_info_bar(display_mode_names[display_test_mode], 900);
}

static void user_display_init(void)
{
  display_test_mode = 0U;
  active_user_input = user_display_input;
  memset(&roll_disp_fps, 0, sizeof(roll_disp_fps));
  astra_push_info_bar(display_mode_names[display_test_mode], 900);
}

static void user_display_loop(void)
{
  char meter[14];
  snprintf(meter, sizeof(meter), "%u FPS", current_fps);
  draw_page_header_roll(display_mode_names[display_test_mode], &roll_disp_fps, meter, (int32_t)current_fps, ASTRA_TONE_ROSE);
  const int16_t top = HEADER_LINE + 4;
  const int16_t height = FOOTER_LINE - top - 2;

  oled_set_draw_color(1);
  switch (display_test_mode)
  {
    case 0:
      astra_driver_set_accent(0, top, LCD_WIDTH, height, ASTRA_TONE_TEST_RED);
      oled_draw_box(0, top, LCD_WIDTH, height);
      break;
    case 1:
      astra_driver_set_accent(0, top, LCD_WIDTH, height, ASTRA_TONE_TEST_GREEN);
      oled_draw_box(0, top, LCD_WIDTH, height);
      break;
    case 2:
      astra_driver_set_accent(0, top, LCD_WIDTH, height, ASTRA_TONE_TEST_BLUE);
      oled_draw_box(0, top, LCD_WIDTH, height);
      break;
    case 3:
      astra_driver_set_accent(0, top, LCD_WIDTH, height, ASTRA_TONE_TEST_WHITE);
      oled_draw_box(0, top, LCD_WIDTH, height);
      break;
    case 4:
      astra_driver_set_accent(0, top, LCD_WIDTH, height, ASTRA_TONE_GRAY_BASE);
      oled_draw_box(0, top, LCD_WIDTH, height);
      break;
    case 5:
    {
      const int16_t cols = LCD_WIDTH / ASTRA_TONE_GRAY_COUNT;
      for (unsigned i = 0; i < ASTRA_TONE_GRAY_COUNT; ++i)
      {
        const int16_t x = (int16_t)(i * (unsigned)cols);
        astra_driver_set_accent(x, 42, cols, 48, (astra_tone_t)(ASTRA_TONE_GRAY_BASE + i));
        oled_draw_box(x, 42, cols, 48);
      }
      astra_set_font(ASTRA_FONT_BODY);
      oled_draw_str(MARGIN, 108, "BLACK");
      draw_right_str(LCD_WIDTH - MARGIN, 108, "WHITE");
      break;
    }
    default:
      oled_draw_frame(0, top, LCD_WIDTH, height);
      for (int16_t x = 16; x < LCD_WIDTH; x += 16) oled_draw_V_line(x, top, height);
      for (int16_t y = (int16_t)(top + 16); y < top + height; y += 16) oled_draw_H_line(0, y, LCD_WIDTH);
      break;
  }
  draw_page_footer(TR("旋转:切图", "Turn:Mode"), TR("返回", "USER:Back"));
}

/* Full-Screen & Interlaced FPS Benchmark User Pages */
static void bench_start(bool interlaced)
{
  benchmark_phase = false;
  benchmark_field_odd = false;
  benchmark_full = !interlaced;
  benchmark_interlaced = interlaced;
  fps_since = HAL_GetTick();
  updated_frames = 0U;
  current_fps = 0U;
  active_user_input = NULL;
}

static void user_fps_init(void)    { bench_start(false); }
static void user_fields_init(void) { bench_start(true); }

static void user_bench_exit(void)
{
  benchmark_full = false;
  benchmark_interlaced = false;
  flushing = false;
  displayed_valid = false;
}

static void user_bench_loop(void)
{
  if (!interlaced_active() || !benchmark_field_odd)
    benchmark_phase = !benchmark_phase;

  astra_driver_set_accent(0, 0, LCD_WIDTH, LCD_HEIGHT, benchmark_phase ? ASTRA_TONE_BENCH_A : ASTRA_TONE_BENCH_B);
  oled_set_draw_color(1);
  oled_draw_box(0, 0, LCD_WIDTH, LCD_HEIGHT);
  oled_set_draw_color(2);
  astra_set_font(ASTRA_FONT_TITLE);
  oled_draw_str(MARGIN, 26, benchmark_interlaced ? "INTERLACED 48M" : "FULL FPS 48M");

  char buf[24];
  snprintf(buf, sizeof(buf), benchmark_interlaced ? "%u FIELDS/s" : "%u FPS", current_fps);
  oled_draw_str(MARGIN, 58, buf);
  if (benchmark_interlaced)
  {
    snprintf(buf, sizeof(buf), "%u FRAMES/s", current_fps / 2U);
    oled_draw_str(MARGIN, 84, buf);
  }
  astra_set_font(ASTRA_FONT_BODY);
  oled_draw_str(MARGIN, 127, "USER: Back");
  oled_set_draw_color(1);
}

/* Input & Curtain Showcase User Page */
static void user_input_demo_key(ui_event_t event)
{
  if (event == UI_NEXT)
  {
    ++input_cnt_next;
  }
  else if (event == UI_PREVIOUS)
  {
    ++input_cnt_prev;
  }
  else if (event == UI_ENTER)
  {
    ++input_cnt_press;
    char msg[28];
    snprintf(msg, sizeof(msg), "Pressed #%lu!", (unsigned long)input_cnt_press);
    astra_push_pop_up(msg, 1000);
  }
}

static void user_input_demo_init(void)
{
  input_cnt_next = 0U;
  input_cnt_prev = 0U;
  input_cnt_press = 0U;
  memset(&roll_in_next, 0, sizeof(roll_in_next));
  memset(&roll_in_prev, 0, sizeof(roll_in_prev));
  memset(&roll_in_press, 0, sizeof(roll_in_press));
  active_user_input = user_input_demo_key;
  astra_push_info_bar("Turn or Click Dial", 1200);
}

static void user_input_demo_loop(void)
{
  char val[16];
  draw_page_header_ex(TR("输入测试", "INPUT DEMO"), "TEST", ASTRA_TONE_AMBER);
  snprintf(val, sizeof(val), "%lu", (unsigned long)input_cnt_next);
  draw_status_row_roll(50, TR("顺时针", "Next"), &roll_in_next, val, (int32_t)input_cnt_next, ASTRA_TONE_BLUE);
  snprintf(val, sizeof(val), "%lu", (unsigned long)input_cnt_prev);
  draw_status_row_roll(74, TR("逆时针", "Previous"), &roll_in_prev, val, (int32_t)input_cnt_prev, ASTRA_TONE_AMBER);
  snprintf(val, sizeof(val), "%lu", (unsigned long)input_cnt_press);
  draw_status_row_roll(98, TR("按下", "Presses"), &roll_in_press, val, (int32_t)input_cnt_press, ASTRA_TONE_MINT);
  draw_page_footer(TR("按下:弹窗", "Dial:PopUp"), TR("返回", "USER:Back"));
}

/* External SPI2 NOR Flash User Page */
static void user_flash_input(ui_event_t event)
{
  if (event != UI_ENTER) return;
  if (device_execute(DEVICE_FLASH_STATUS))
    astra_push_info_bar(TR("正在自检闪存...", "Testing Flash..."), 900);
  else
    astra_push_pop_up(TR("闪存忙或未检出", "Flash Busy/N/A"), 1100);
}

static void user_flash_init(void)
{
  active_user_input = user_flash_input;
  memset(&roll_flash_ms, 0, sizeof(roll_flash_ms));
}

static void user_flash_loop(void)
{
  const ext_flash_info_t *fl = ext_flash_info();
  char val[24];
  char hdr[12];
  if (fl->detected)
    snprintf(hdr, sizeof(hdr), "%luMB", (unsigned long)(fl->capacity_bytes >> 20U));
  else
    snprintf(hdr, sizeof(hdr), "N/A");
  draw_page_header_ex(TR("外置闪存", "SPI FLASH"), hdr, fl->detected ? ASTRA_TONE_MINT : ASTRA_TONE_ROSE);

  draw_status_row(44, TR("型号", "Chip"), fl->model_name, fl->detected ? ASTRA_TONE_MINT : ASTRA_TONE_ROSE);

  snprintf(val, sizeof(val), "%02X %02X %02X",
           (unsigned)fl->jedec[0], (unsigned)fl->jedec[1], (unsigned)fl->jedec[2]);
  draw_status_row(65, "JEDEC", val, ASTRA_TONE_BLUE);

  if (fl->detected)
  {
    snprintf(val, sizeof(val), "%02X%02X%02X%02X%02X%02X%02X%02X",
             (unsigned)fl->uid[0], (unsigned)fl->uid[1], (unsigned)fl->uid[2], (unsigned)fl->uid[3],
             (unsigned)fl->uid[4], (unsigned)fl->uid[5], (unsigned)fl->uid[6], (unsigned)fl->uid[7]);
    draw_status_row(86, "UID", val, ASTRA_TONE_SLATE);
  }
  else
  {
    draw_status_row(86, TR("总线", "Bus"), "SPI2 PB1", ASTRA_TONE_SLATE);
  }

  astra_tone_t t_tone = ASTRA_TONE_SLATE;
  if (fl->test_state == EXT_FLASH_TEST_PASS)
  {
    snprintf(val, sizeof(val), "%lums", (unsigned long)fl->test_elapsed_ms);
    draw_status_row_prefix_roll(107, TR("读写测试", "R/W Test"), TR("通过 ", "PASS "),
                                &roll_flash_ms, val, (int32_t)fl->test_elapsed_ms, ASTRA_TONE_MINT);
  }
  else
  {
    if (fl->test_state == EXT_FLASH_TEST_FAIL)
    {
      snprintf(val, sizeof(val), "%s", TR("失败", "FAIL"));
      t_tone = ASTRA_TONE_ROSE;
    }
    else if (fl->test_state == EXT_FLASH_TEST_RUNNING)
    {
      snprintf(val, sizeof(val), "%s", TR("测试中..", "Running.."));
      t_tone = ASTRA_TONE_AMBER;
    }
    else
    {
      snprintf(val, sizeof(val), "%s", TR("空闲", "Idle"));
    }
    draw_status_row(107, TR("读写测试", "R/W Test"), val, t_tone);
  }
  if (fl->test_state == EXT_FLASH_TEST_RUNNING)
  {
    const int16_t vw = oled_get_str_width(val);
    const int16_t sx = (int16_t)(LCD_WIDTH - MARGIN - vw - 12);
    astra_driver_set_accent((int16_t)(sx - 8), 94, 16, 16, ASTRA_TONE_AMBER);
    oled_set_draw_color(1);
    astra_draw_spinner(sx, 101, 5, HAL_GetTick());
  }
  draw_page_footer(fl->detected ? TR("按下:自检", "Dial:Test") : TR("未检出", "No Chip"), TR("返回", "USER:Back"));
}

/* System Info & Live Task Top User Page (Turn Dial flips 1/2 <-> 2/2) */
static void cb_system_reset_dialog(int choice)
{
  if (choice != 1)
  {
    astra_push_info_bar(TR("已取消重置", "Reset Canceled"), 900);
    return;
  }
  if (device_reset_settings())
    astra_push_pop_up(TR("已恢复默认设置", "Defaults Restored"), 1300);
  else
    astra_push_pop_up(TR("重置失败", "Reset Failed"), 1200);
}

static void reset_system_rolls(void)
{
  memset(&roll_sys_up, 0, sizeof(roll_sys_up));
  memset(&roll_sys_err, 0, sizeof(roll_sys_err));
  memset(&roll_sys_nvm, 0, sizeof(roll_sys_nvm));
  memset(roll_top_max, 0, sizeof(roll_top_max));
  memset(roll_top_cpu, 0, sizeof(roll_top_cpu));
}

static void user_system_input(ui_event_t event)
{
  if (event == UI_NEXT || event == UI_PREVIOUS)
  {
    sys_page ^= 1U;
    reset_system_rolls();
    return;
  }
  if (event != UI_ENTER) return;

  if (sys_page == 1U)
  {
    sched_reset_stats();
    astra_push_info_bar(TR("统计已清零", "Top Stats Reset"), 900);
    return;
  }

  astra_push_dialog(TR("恢复默认", "Factory Reset"),
                    TR("清除已保存参数?", "Restore all defaults?"),
                    TR("取消", "Cancel"), TR("重置", "Reset"),
                    0, cb_system_reset_dialog);
}

static void user_system_init(void)
{
  sys_page = 0U;
  reset_system_rolls();
  active_user_input = user_system_input;
}

static void draw_task_top_page(void)
{
  draw_page_header_ex(TR("任务监控", "TASK TOP"), "2/2", ASTRA_TONE_BLUE);

  const uint32_t win_ms = sched_window_ms(HAL_GetTick());
  const unsigned total = sched_task_count();
  /* Show the 4 most active tasks (preferring display, device, console, input). */
  unsigned shown = 0U;
  for (unsigned idx = total; idx > 0U && shown < 4U; --idx)
  {
    const sched_task_t *t = sched_task_info(idx - 1U);
    if (t == NULL) continue;
    if (total > 4U && strcmp(t->name, "heartbeat") == 0) continue;

    const int16_t y = (int16_t)(44 + shown * 21);
    const uint32_t cpu_x10 = (uint32_t)(t->total_us / win_ms);
    const uint32_t pct = cpu_x10 / 10U;
    char buf[16];

    astra_set_font(ASTRA_FONT_BODY);
    oled_set_draw_color(1);
    snprintf(buf, sizeof(buf), "%.7s", t->name);
    oled_draw_str(MARGIN, y, buf);

    snprintf(buf, sizeof(buf), "%luu", (unsigned long)t->max_us);
    astra_driver_set_accent(82, (int16_t)(y - 13), 66, 16, ASTRA_TONE_SLATE);
    (void)astra_roll_step(&roll_top_max[shown], buf, (int32_t)t->max_us);
    astra_roll_draw_left(&roll_top_max[shown], 84, y, 80, (int16_t)(y - 15), 148, (int16_t)(y + 4));
    u8g2_SetMaxClipWindow(&astra_u8g2);

    /* Compact CPU% bar + readout on the right */
    const astra_tone_t bar_tone = (pct >= 50U) ? ASTRA_TONE_ROSE : (pct >= 15U ? ASTRA_TONE_AMBER : ASTRA_TONE_MINT);
    astra_driver_set_accent(150, (int16_t)(y - 13), LCD_WIDTH - 150, 16, bar_tone);
    int16_t fill = (int16_t)((cpu_x10 * 26U) / 1000U);
    if (fill > 26) fill = 26;
    if (fill == 0 && cpu_x10 > 0U) fill = 1;
    oled_draw_frame(150, (int16_t)(y - 9), 28, 8);
    if (fill > 0) oled_draw_box(151, (int16_t)(y - 8), fill, 6);

    snprintf(buf, sizeof(buf), "%lu.%lu%%", (unsigned long)(cpu_x10 / 10U), (unsigned long)(cpu_x10 % 10U));
    (void)astra_roll_step(&roll_top_cpu[shown], buf, (int32_t)cpu_x10);
    astra_roll_draw_right(&roll_top_cpu[shown], (int16_t)(LCD_WIDTH - MARGIN), y,
                          178, (int16_t)(y - 15), LCD_WIDTH, (int16_t)(y + 4));
    u8g2_SetMaxClipWindow(&astra_u8g2);
    ++shown;
  }

  if (shown == 0U)
  {
    draw_status_row(65, "Scheduler", "Idle", ASTRA_TONE_SLATE);
  }
  draw_page_footer(TR("旋转:系统", "Turn:Sys"), TR("按下:清零", "Dial:Clr"));
}

static void user_system_loop(void)
{
  if (sys_page == 1U)
  {
    draw_task_top_page();
    return;
  }

  char val[24];
  draw_page_header_ex(TR("系统信息", "SYSTEM"), "1/2", ASTRA_TONE_AMBER);

  const uint32_t up_s = HAL_GetTick() / 1000U;
  if (up_s >= 60U)
    snprintf(val, sizeof(val), "%lum %02lus", (unsigned long)(up_s / 60U), (unsigned long)(up_s % 60U));
  else
    snprintf(val, sizeof(val), "%lu s", (unsigned long)up_s);
  draw_status_row_roll(44, TR("运行时间", "Uptime"), &roll_sys_up, val, (int32_t)up_s, ASTRA_TONE_NEUTRAL);

  const uint32_t errs = console_rx_errors();
  snprintf(val, sizeof(val), "%lu", (unsigned long)errs);
  draw_status_row_roll(65, TR("串口错误", "UART err"), &roll_sys_err, val, (int32_t)errs,
                       errs == 0U ? ASTRA_TONE_MINT : ASTRA_TONE_ROSE);

  const uint16_t saves = device_settings_saved_count();
  if (saves > 0U)
  {
    snprintf(val, sizeof(val), "#%u", (unsigned)saves);
    draw_status_row_prefix_roll(86, TR("参数存档", "NVM CFG"), TR("已存 ", "Saved "),
                                &roll_sys_nvm, val, (int32_t)saves, ASTRA_TONE_MINT);
  }
  else
  {
    draw_status_row(86, TR("参数存档", "NVM CFG"), TR("默认", "Default"), ASTRA_TONE_SLATE);
  }

  draw_status_row(107, TR("屏幕DMA", "SPI1 DMA"), tft_dma_enabled() ? "ON 48M" : "Fallback",
                  tft_dma_enabled() ? ASTRA_TONE_MINT : ASTRA_TONE_AMBER);
  draw_page_footer(TR("旋转:任务", "Turn:Top"), TR("按下:重置", "Dial:Rst"));
}

/* About / Immutable Hardware Traceability User Page (Turn Dial flips 1/2 <-> 2/2) */
static void user_about_input(ui_event_t event)
{
  if (event == UI_NEXT || event == UI_PREVIOUS || event == UI_ENTER)
  {
    about_page ^= 1U;
  }
}

static void user_about_init(void)
{
  about_page = 0U;
  active_user_input = user_about_input;
}

static void user_about_loop(void)
{
  const identity_info_t *id = identity_info();
  char buf[28];

  if (about_page == 0U)
  {
    const bool locked_ok = (id->state == IDENTITY_PROVISIONED) && id->otp_hw_locked;
    const bool bad = (id->state == IDENTITY_UID_MISMATCH || id->state == IDENTITY_CORRUPT);
    const astra_tone_t hdr_tone = bad ? ASTRA_TONE_ROSE : (locked_ok ? ASTRA_TONE_MINT : ASTRA_TONE_AMBER);
    const char *hdr_tag = bad ? "ERR!" : (locked_ok ? "LOCKED" : "DEV");
    draw_page_header_ex(NEKOLAB_SHORT_NAME, hdr_tag, hdr_tone);

    draw_status_row(44, "SN", id->sn, hdr_tone);

    char hw_s[12];
    identity_format_hw_rev(id->hw_rev, hw_s, sizeof(hw_s));
    snprintf(buf, sizeof(buf), "%s %s", id->batch, hw_s);
    draw_status_row(65, TR("批次", "Batch"), buf, ASTRA_TONE_BLUE);

    snprintf(buf, sizeof(buf), "%s+%s", NEKOLAB_FW_VERSION, NEKOLAB_GIT_HASH);
    draw_status_row(86, TR("固件", "FW"), buf, ASTRA_TONE_NEUTRAL);

    const char *otp_txt = bad ? TR("校验异常", "TAMPER!")
                        : (locked_ok ? TR("OTP 锁定", "OTP LOCK")
                           : (id->state == IDENTITY_PROVISIONED ? TR("未锁写保护", "UNLOCKED")
                              : TR("未写号", "BLANK")));
    draw_status_row(107, TR("防伪", "OTP"), otp_txt, hdr_tone);

    draw_page_footer(TR("旋转:UID溯源", "Turn:UID"), TR("返回", "USER:Back"));
    return;
  }

  draw_page_header_ex(TR("硬件溯源", "TRACE ID"), "2/2", ASTRA_TONE_BLUE);

  snprintf(buf, sizeof(buf), "%.12s", id->uid_hex);
  draw_status_row(44, "UID-H", buf, ASTRA_TONE_BLUE);

  snprintf(buf, sizeof(buf), "%.12s", id->uid_hex + 12);
  draw_status_row(65, "UID-L", buf, ASTRA_TONE_BLUE);

  draw_status_row(86, "Token", id->uid_token, ASTRA_TONE_AMBER);

  const ext_flash_info_t *fl = ext_flash_info();
  if (fl->detected)
  {
    snprintf(buf, sizeof(buf), "%02X%02X%02X%02X%02X%02X%02X%02X",
             (unsigned)fl->uid[0], (unsigned)fl->uid[1], (unsigned)fl->uid[2], (unsigned)fl->uid[3],
             (unsigned)fl->uid[4], (unsigned)fl->uid[5], (unsigned)fl->uid[6], (unsigned)fl->uid[7]);
    draw_status_row(107, "Flash", buf, ASTRA_TONE_SLATE);
  }
  else
  {
    draw_status_row(107, "Flash", "N/A", ASTRA_TONE_SLATE);
  }

  draw_page_footer(TR("旋转:关于本机", "Turn:About"), TR("返回", "USER:Back"));
}

/* ---------- Standby Dashboard (2x2 Instrument Cards with Odometer Numbers) ---------- */

static void draw_dash_card_roll(int16_t x, int16_t y, int16_t w, int16_t h,
                                const char *label,
                                astra_roll_t *sub_roll, const char *sub, int32_t sub_key,
                                const char *val_prefix,
                                astra_roll_t *val_roll, const char *value, int32_t val_key,
                                astra_tone_t tone)
{
  astra_driver_set_accent(x, y, w, h, tone);
  oled_set_draw_color(1);
  oled_draw_R_frame(x, y, w, h, 3);

  astra_set_font(ASTRA_FONT_BODY);
  oled_draw_str((int16_t)(x + 5), (int16_t)(y + 17), label);
  if (sub != NULL && sub[0] != '\0')
  {
    if (sub_roll != NULL)
    {
      (void)astra_roll_step(sub_roll, sub, sub_key);
      astra_roll_draw_right(sub_roll, (int16_t)(x + w - 5), (int16_t)(y + 17),
                            (int16_t)(x + 2), (int16_t)(y + 2), (int16_t)(x + w - 2), (int16_t)(y + 20));
      u8g2_SetMaxClipWindow(&astra_u8g2);
    }
    else
    {
      draw_right_str((int16_t)(x + w - 5), (int16_t)(y + 17), sub);
    }
  }

  astra_set_font(ASTRA_FONT_TITLE);
  int16_t vx = (int16_t)(x + 5);
  const int16_t vy = (int16_t)(y + h - 5);
  if (val_prefix != NULL && val_prefix[0] != '\0')
  {
    oled_draw_str(vx, vy, val_prefix);
    vx = (int16_t)(vx + oled_get_str_width(val_prefix));
  }
  if (value != NULL && value[0] != '\0')
  {
    if (val_roll != NULL)
    {
      (void)astra_roll_step(val_roll, value, val_key);
      astra_roll_draw_left(val_roll, vx, vy,
                           (int16_t)(x + 2), (int16_t)(y + 19), (int16_t)(x + w - 2), (int16_t)(y + h - 2));
      u8g2_SetMaxClipWindow(&astra_u8g2);
    }
    else
    {
      oled_draw_str(vx, vy, value);
    }
  }
}

static void draw_standby_dashboard(void)
{
  const device_state_t *s = device_state();
  char val[16];
  char sub[12];
  draw_page_header_ex(NEKOLAB_SHORT_NAME, auto_standby_active ? TR("自动", "Auto") : TR("待机", "Standby"), ASTRA_TONE_BLUE);

  /* 2x2 rounded dashboard cards: y = 28..110 (39 px each + 4 px gap), all live numbers roll */
  if (s->adc_valid)
  {
    if (!stby_mv_valid || !roll_stby_adc_mv.active
        || (int32_t)s->adc_mv - (int32_t)stby_shown_mv >= 12
        || (int32_t)stby_shown_mv - (int32_t)s->adc_mv >= 12)
    {
      stby_shown_mv = s->adc_mv;
      stby_mv_valid = true;
    }
    const unsigned pct = (unsigned)((uint32_t)stby_shown_mv * 100U / 3300U);
    snprintf(sub, sizeof(sub), "%u%%", pct);
    snprintf(val, sizeof(val), "%umV", (unsigned)stby_shown_mv);
    draw_dash_card_roll(8, 28, 110, 39, "ADC",
                        &roll_stby_adc_pct, sub, (int32_t)pct,
                        NULL, &roll_stby_adc_mv, val, (int32_t)stby_shown_mv,
                        ASTRA_TONE_MINT);
  }
  else
  {
    draw_dash_card_roll(8, 28, 110, 39, "ADC", NULL, "N/A", 0, NULL, NULL, "--", 0, ASTRA_TONE_MINT);
  }

  if (s->pwm_freq_hz >= 1000U)
    snprintf(sub, sizeof(sub), "%lukHz", (unsigned long)(s->pwm_freq_hz / 1000U));
  else
    snprintf(sub, sizeof(sub), "%luHz", (unsigned long)s->pwm_freq_hz);
  if (s->pwm_on)
  {
    snprintf(val, sizeof(val), "%u%%", (unsigned)s->pwm_duty);
    draw_dash_card_roll(122, 28, 110, 39, "PWM",
                        &roll_stby_pwm_hz, sub, (int32_t)s->pwm_freq_hz,
                        TR("开 ", "ON "), &roll_stby_pwm_val, val, (int32_t)s->pwm_duty,
                        ASTRA_TONE_BLUE);
  }
  else
  {
    draw_dash_card_roll(122, 28, 110, 39, "PWM",
                        &roll_stby_pwm_hz, sub, (int32_t)s->pwm_freq_hz,
                        NULL, NULL, TR("关闭", "OFF"), 0,
                        ASTRA_TONE_SLATE);
  }

  snprintf(sub, sizeof(sub), "%u%%", (unsigned)s->rgb_brightness);
  draw_dash_card_roll(8, 71, 110, 39, "RGB",
                      &roll_stby_rgb_pct, sub, (int32_t)s->rgb_brightness,
                      NULL, NULL, tr_rgb_name(s->rgb_index), 0,
                      s->rgb_ready ? rgb_index_tone(s->rgb_index) : ASTRA_TONE_SLATE);

  const uint32_t up_s = HAL_GetTick() / 1000U;
  if (up_s >= 60U)
    snprintf(val, sizeof(val), "%lum%02lus", (unsigned long)(up_s / 60U), (unsigned long)(up_s % 60U));
  else
    snprintf(val, sizeof(val), "%lus", (unsigned long)up_s);
  draw_dash_card_roll(122, 71, 110, 39, TR("系统", "SYS"),
                      NULL, tft_dma_enabled() ? "DMA" : "CPU", 0,
                      NULL, &roll_stby_uptime, val, (int32_t)up_s,
                      ASTRA_TONE_AMBER);

  char mhz[12];
  snprintf(mhz, sizeof(mhz), "%luMHz", (unsigned long)(SystemCoreClock / 1000000U));
  draw_page_footer(auto_standby_active ? TR("任意键:唤醒", "Any:Wake") : TR("任意键:菜单", "Any:Menu"), mhz);
}

/* ---------- Menu Tree Construction ---------- */

static void add_uart_submenu(astra_list_item_t *parent, unsigned port,
                             void (*sync_fn)(void), void (*en_fn)(void),
                             void (*baud_fn)(void), void (*fmt_fn)(void),
                             void (*tx_fn)(void), void (*traffic_init)(void))
{
  astra_list_item_t *sub = astra_new_list_item(uart_ports[port].name, list_icon);
  astra_item_set_tone(sub, ASTRA_TONE_BLUE);
  astra_item_set_badge(sub, badge_uart_state[port]);
  astra_push_item_to_list(parent, sub);

  astra_list_item_t *en = astra_new_switch_item("Enabled", &ui_uart_en[port], sync_fn, en_fn, power_icon);
  astra_item_set_tone(en, ASTRA_TONE_BLUE);
  reg_label(en, "启用端口", "Enabled");
  astra_push_item_to_list(sub, en);

  astra_list_item_t *baud = astra_new_slider_item("Baud", &ui_uart_baud_idx[port], 1, 0, UART_BAUD_COUNT - 1,
                                                  sync_fn, baud_fn, slider_icon);
  astra_slider_set_formatter(baud, fmt_uart_baud);
  astra_slider_set_wrap(baud, true);
  astra_item_set_tone(baud, ASTRA_TONE_BLUE);
  reg_label(baud, "波特率", "Baud");
  astra_push_item_to_list(sub, baud);

  astra_list_item_t *fmt = astra_new_slider_item("Format", &ui_uart_fmt_idx[port], 1, 0, UART_FORMAT_COUNT - 1,
                                                 sync_fn, fmt_fn, flag_icon);
  astra_slider_set_formatter(fmt, fmt_uart_format);
  astra_slider_set_wrap(fmt, true);
  astra_item_set_tone(fmt, ASTRA_TONE_BLUE);
  reg_label(fmt, "帧格式", "Format");
  astra_push_item_to_list(sub, fmt);

  astra_list_item_t *tx = astra_new_button_item("Send Test", tx_fn, plus_icon);
  astra_item_set_tone(tx, ASTRA_TONE_BLUE);
  reg_label(tx, "发送测试", "Send Test");
  astra_push_item_to_list(sub, tx);

  astra_list_item_t *tr = astra_new_user_item("Traffic", traffic_init, user_uart_loop, user_clear_input, user_icon);
  astra_item_set_tone(tr, ASTRA_TONE_BLUE);
  reg_label(tr, "收发统计", "Traffic");
  astra_push_item_to_list(sub, tr);
}

static void build_menu_tree(void)
{
  ui_label_count = 0U;
  applied_lang = -1;
  astra_list_item_t *root = astra_get_root_list();

  /* 1. Peripherals (one dedicated operation window per peripheral) */
  astra_list_item_t *periph = astra_new_list_item("Peripherals", wave_icon);
  astra_item_set_tone(periph, ASTRA_TONE_MINT);
  reg_label(periph, "外设控制", "Peripherals");
  astra_push_item_to_list(root, periph);
  {
    /* ADC oscilloscope window */
    astra_list_item_t *adc = astra_new_user_item("ADC PA2", user_adc_init, user_adc_loop, user_clear_input, wave_icon);
    astra_item_set_tone(adc, ASTRA_TONE_MINT);
    astra_item_set_badge(adc, badge_adc);
    reg_label(adc, "ADC 示波", "ADC PA2");
    astra_push_item_to_list(periph, adc);

    /* PWM single window: PWM Output / PWM Hz / PWM Duty */
    astra_list_item_t *pwm = astra_new_list_item("PWM", wave_icon);
    astra_item_set_tone(pwm, ASTRA_TONE_MINT);
    astra_item_set_badge(pwm, badge_pwm);
    reg_label(pwm, "PWM 输出", "PWM");
    astra_push_item_to_list(periph, pwm);
    {
      astra_list_item_t *pwm_sw = astra_new_switch_item("PWM Output", &ui_pwm_on, cb_pwm_sync, cb_pwm_toggle, power_icon);
      astra_item_set_tone(pwm_sw, ASTRA_TONE_MINT);
      reg_label(pwm_sw, "PWM 开关", "PWM Output");
      astra_push_item_to_list(pwm, pwm_sw);

      astra_list_item_t *pwm_hz = astra_new_slider_item("PWM Hz", &ui_pwm_freq_idx, 1, 0, PWM_FREQ_COUNT - 1,
                                                        cb_pwm_freq_sync, cb_pwm_freq_confirm, slider_icon);
      astra_slider_set_change_callback(pwm_hz, cb_pwm_freq_change);
      astra_slider_set_cancel_callback(pwm_hz, cb_pwm_freq_cancel);
      astra_slider_set_formatter(pwm_hz, fmt_pwm_freq);
      astra_slider_set_wrap(pwm_hz, true);
      astra_item_set_tone(pwm_hz, ASTRA_TONE_MINT);
      reg_label(pwm_hz, "PWM 频率", "PWM Hz");
      astra_push_item_to_list(pwm, pwm_hz);

      astra_list_item_t *pwm_duty = astra_new_slider_item("PWM Duty", &ui_pwm_duty, 1, 0, 100,
                                                          cb_pwm_duty_sync, cb_pwm_duty_confirm, slider_icon);
      astra_slider_set_change_callback(pwm_duty, cb_pwm_duty_change);
      astra_slider_set_cancel_callback(pwm_duty, cb_pwm_duty_cancel);
      astra_slider_set_formatter(pwm_duty, fmt_percent);
      astra_slider_set_accel(pwm_duty, true);
      astra_item_set_tone(pwm_duty, ASTRA_TONE_MINT);
      reg_label(pwm_duty, "PWM 占空比", "PWM Duty");
      astra_push_item_to_list(pwm, pwm_duty);
    }

    /* Buzzer window (flattened: direct access to Piano / Custom Hz / Volume / Boot SFX / Play Beep / Key Sound) */
    astra_list_item_t *buzzer = astra_new_list_item("Buzzer", note_icon);
    astra_item_set_tone(buzzer, ASTRA_TONE_MINT);
    astra_item_set_badge(buzzer, badge_tone);
    reg_label(buzzer, "蜂鸣器", "Buzzer");
    astra_push_item_to_list(periph, buzzer);
    {
      astra_list_item_t *note = astra_new_user_item("Piano (Do-Si)", user_piano_init, user_piano_loop,
                                                    user_piano_exit, note_icon);
      astra_item_set_tone(note, ASTRA_TONE_MINT);
      astra_item_set_badge(note, badge_note);
      reg_label(note, "七阶钢琴", "Piano (Do-Si)");
      astra_push_item_to_list(buzzer, note);
      item_tone_note = note;

      astra_list_item_t *hz = astra_new_slider_item("Custom Hz", &ui_buzzer_custom_hz, 1,
                                                    DEVICE_BUZZER_HZ_MIN, DEVICE_BUZZER_HZ_MAX,
                                                    cb_buzzer_hz_sync, cb_buzzer_hz_confirm, slider_icon);
      astra_slider_set_change_callback(hz, cb_buzzer_hz_change);
      astra_slider_set_cancel_callback(hz, cb_buzzer_hz_cancel);
      astra_slider_set_formatter(hz, fmt_hz);
      astra_slider_set_accel(hz, true);
      astra_item_set_tone(hz, ASTRA_TONE_MINT);
      reg_label(hz, "自定义频率", "Custom Hz");
      astra_push_item_to_list(buzzer, hz);
      item_tone_custom = hz;

      astra_list_item_t *vol = astra_new_slider_item("Volume", &ui_buzzer_volume, 1, 0, 100,
                                                     cb_buzzer_vol_sync, cb_buzzer_vol_confirm, slider_icon);
      astra_slider_set_change_callback(vol, cb_buzzer_vol_change);
      astra_slider_set_cancel_callback(vol, cb_buzzer_vol_cancel);
      astra_slider_set_formatter(vol, fmt_percent);
      astra_slider_set_accel(vol, true);
      astra_item_set_tone(vol, ASTRA_TONE_MINT);
      reg_label(vol, "音量", "Volume");
      astra_push_item_to_list(buzzer, vol);

      astra_list_item_t *boot_sfx = astra_new_slider_item("Boot SFX", &ui_boot_sound, 1, 0, DEVICE_BOOT_SOUND_COUNT - 1,
                                                          cb_boot_sound_sync, cb_boot_sound_confirm, note_icon);
      astra_slider_set_change_callback(boot_sfx, cb_boot_sound_change);
      astra_slider_set_cancel_callback(boot_sfx, cb_boot_sound_cancel);
      astra_slider_set_formatter(boot_sfx, fmt_boot_sound);
      astra_slider_set_wrap(boot_sfx, true);
      astra_item_set_tone(boot_sfx, ASTRA_TONE_MINT);
      reg_label(boot_sfx, "开机音效", "Boot SFX");
      astra_push_item_to_list(buzzer, boot_sfx);

      astra_list_item_t *beep = astra_new_button_item("Play Beep", cb_beep_play, plus_icon);
      astra_item_set_tone(beep, ASTRA_TONE_MINT);
      reg_label(beep, "试听蜂鸣", "Play Beep");
      astra_push_item_to_list(buzzer, beep);

      astra_list_item_t *ks = astra_new_switch_item("Key Sound", &ui_key_sound, cb_key_sound_sync, cb_key_sound_toggle, switch_icon);
      astra_item_set_tone(ks, ASTRA_TONE_MINT);
      reg_label(ks, "按键音效", "Key Sound");
      astra_push_item_to_list(buzzer, ks);
    }

    /* RGB LED single window: Color / Brightness */
    astra_list_item_t *rgb = astra_new_list_item("RGB LED", bulb_icon);
    astra_item_set_tone(rgb, ASTRA_TONE_MINT);
    astra_item_set_badge(rgb, badge_rgb);
    reg_label(rgb, "RGB 彩灯", "RGB LED");
    astra_push_item_to_list(periph, rgb);
    item_rgb_menu = rgb;
    {
      astra_list_item_t *col = astra_new_slider_item("Color", &ui_rgb_color, 1, 0, 3,
                                                     cb_rgb_color_sync, cb_rgb_color_confirm, bulb_icon);
      astra_slider_set_change_callback(col, cb_rgb_color_change);
      astra_slider_set_cancel_callback(col, cb_rgb_color_cancel);
      astra_slider_set_formatter(col, fmt_rgb_color);
      astra_slider_set_wrap(col, true);
      astra_item_set_tone(col, ASTRA_TONE_MINT);
      reg_label(col, "RGB 颜色", "Color");
      astra_push_item_to_list(rgb, col);
      item_rgb_color = col;

      astra_list_item_t *rgb_b = astra_new_slider_item("Brightness", &ui_rgb_brightness, 1, 0, 100,
                                                       cb_rgb_bright_sync, cb_rgb_bright_confirm, slider_icon);
      astra_slider_set_change_callback(rgb_b, cb_rgb_bright_change);
      astra_slider_set_cancel_callback(rgb_b, cb_rgb_bright_cancel);
      astra_slider_set_formatter(rgb_b, fmt_percent);
      astra_slider_set_accel(rgb_b, true);
      astra_item_set_tone(rgb_b, ASTRA_TONE_MINT);
      reg_label(rgb_b, "RGB 亮度", "Brightness");
      astra_push_item_to_list(rgb, rgb_b);
    }

    /* External SPI2 NOR Flash (PY25Q128HA 16 MiB) */
    astra_list_item_t *fl_item = astra_new_user_item("SPI Flash", user_flash_init, user_flash_loop, user_clear_input, chip_icon);
    astra_item_set_tone(fl_item, ASTRA_TONE_MINT);
    astra_item_set_badge(fl_item, badge_flash);
    reg_label(fl_item, "SPI 闪存", "SPI Flash");
    astra_push_item_to_list(periph, fl_item);
    item_flash_menu = fl_item;
  }

  /* 2. UART Ports */
  astra_list_item_t *uarts = astra_new_list_item("UART Ports", list_icon);
  astra_item_set_tone(uarts, ASTRA_TONE_BLUE);
  reg_label(uarts, "UART 串口", "UART Ports");
  astra_push_item_to_list(root, uarts);
  {
    add_uart_submenu(uarts, 0, cb_u0_sync, cb_u0_en, cb_u0_baud, cb_u0_fmt, cb_u0_tx, user_u0_init);

    astra_list_item_t *u2 = astra_new_user_item("USART2 DBG", user_u1_init, user_uart_loop, user_clear_input, user_icon);
    astra_item_set_tone(u2, ASTRA_TONE_BLUE);
    astra_item_set_badge(u2, badge_uart_state[1]);
    reg_label(u2, "USART2 调试", "USART2 DBG");
    astra_push_item_to_list(uarts, u2);

    add_uart_submenu(uarts, 2, cb_u2_sync, cb_u2_en, cb_u2_baud, cb_u2_fmt, cb_u2_tx, user_u2_init);
    add_uart_submenu(uarts, 3, cb_u3_sync, cb_u3_en, cb_u3_baud, cb_u3_fmt, cb_u3_tx, user_u3_init);
  }

  /* 3. TFT & Bench (pure display tests & FPS benchmarks) */
  astra_list_item_t *tft = astra_new_list_item("TFT & Bench", flag_icon);
  astra_item_set_tone(tft, ASTRA_TONE_ROSE);
  reg_label(tft, "TFT 屏幕测试", "TFT & Bench");
  astra_push_item_to_list(root, tft);
  {
    astra_list_item_t *pat = astra_new_button_item("Color Pattern", cb_tft_pattern, flag_icon);
    astra_item_set_tone(pat, ASTRA_TONE_ROSE);
    reg_label(pat, "彩条自检", "Color Pattern");
    astra_push_item_to_list(tft, pat);

    astra_list_item_t *disp = astra_new_user_item("Display Test", user_display_init, user_display_loop, user_clear_input, user_icon);
    astra_item_set_tone(disp, ASTRA_TONE_ROSE);
    reg_label(disp, "屏幕测试", "Display Test");
    astra_push_item_to_list(tft, disp);

    astra_list_item_t *fps = astra_new_user_item("Full FPS", user_fps_init, user_bench_loop, user_bench_exit, wave_icon);
    astra_item_set_tone(fps, ASTRA_TONE_ROSE);
    reg_label(fps, "全屏 FPS", "Full FPS");
    astra_push_item_to_list(tft, fps);

    astra_list_item_t *flds = astra_new_user_item("Interlaced", user_fields_init, user_bench_loop, user_bench_exit, wave_icon);
    astra_item_set_tone(flds, ASTRA_TONE_ROSE);
    reg_label(flds, "隔行 FPS", "Interlaced");
    astra_push_item_to_list(tft, flds);
  }

  /* 4. Widget Demo (Astra Lite Popups, Info Bar, Switch, Slider, Curtain) */
  astra_list_item_t *demo = astra_new_list_item("Widget Demo", plus_icon);
  astra_item_set_tone(demo, ASTRA_TONE_AMBER);
  reg_label(demo, "控件演示", "Widget Demo");
  astra_push_item_to_list(root, demo);
  {
    astra_list_item_t *ib = astra_new_button_item("Push Info Bar", cb_demo_info_bar, flag_icon);
    astra_item_set_tone(ib, ASTRA_TONE_MINT);
    reg_label(ib, "顶部信息栏", "Push Info Bar");
    astra_push_item_to_list(demo, ib);

    astra_list_item_t *pu = astra_new_button_item("Push Pop-Up", cb_demo_popup, plus_icon);
    astra_item_set_tone(pu, ASTRA_TONE_AMBER);
    reg_label(pu, "居中弹窗", "Push Pop-Up");
    astra_push_item_to_list(demo, pu);

    astra_list_item_t *sw = astra_new_switch_item("Demo Switch", &demo_switch_val, NULL, cb_demo_switch, switch_icon);
    astra_item_set_tone(sw, ASTRA_TONE_MINT);
    reg_label(sw, "示例开关", "Demo Switch");
    astra_push_item_to_list(demo, sw);

    astra_list_item_t *sl = astra_new_slider_item("Demo Slider", &demo_slider_val, 1, 0, 100,
                                                  NULL, cb_demo_slider_confirm, slider_icon);
    astra_slider_set_accel(sl, true);
    astra_item_set_tone(sl, ASTRA_TONE_AMBER);
    reg_label(sl, "示例滑块", "Demo Slider");
    astra_push_item_to_list(demo, sl);

    astra_list_item_t *ct = astra_new_user_item("Input & Curtain", user_input_demo_init, user_input_demo_loop, user_clear_input, user_icon);
    astra_item_set_tone(ct, ASTRA_TONE_ROSE);
    reg_label(ct, "输入与幕布", "Input & Curtain");
    astra_push_item_to_list(demo, ct);

    astra_list_item_t *dlg = astra_new_button_item("Confirm Dialog", cb_demo_dialog, flag_icon);
    astra_item_set_tone(dlg, ASTRA_TONE_AMBER);
    reg_label(dlg, "确认弹窗", "Confirm Dialog");
    astra_push_item_to_list(demo, dlg);
  }

  /* 5. System & Settings (System Info / About / Auto Standby / Language) */
  astra_list_item_t *sys_menu = astra_new_list_item("System", gear_icon);
  astra_item_set_tone(sys_menu, ASTRA_TONE_AMBER);
  reg_label(sys_menu, "系统与设置", "System");
  astra_push_item_to_list(root, sys_menu);
  {
    astra_list_item_t *sys = astra_new_user_item("System Info", user_system_init, user_system_loop, user_clear_input, chip_icon);
    astra_item_set_tone(sys, ASTRA_TONE_AMBER);
    reg_label(sys, "系统信息", "System Info");
    astra_push_item_to_list(sys_menu, sys);

    astra_list_item_t *about = astra_new_user_item("About", user_about_init, user_about_loop, user_clear_input, chip_icon);
    astra_item_set_tone(about, ASTRA_TONE_MINT);
    reg_label(about, "关于本机", "About");
    astra_push_item_to_list(sys_menu, about);

    astra_list_item_t *idle = astra_new_slider_item("Auto Standby", &ui_auto_standby, 1, 0, DEVICE_STANDBY_COUNT - 1,
                                                    cb_auto_standby_sync, cb_auto_standby_confirm, power_icon);
    astra_slider_set_formatter(idle, fmt_auto_standby);
    astra_slider_set_wrap(idle, true);
    astra_item_set_tone(idle, ASTRA_TONE_AMBER);
    reg_label(idle, "自动待机", "Auto Standby");
    astra_push_item_to_list(sys_menu, idle);

    astra_list_item_t *lang = astra_new_slider_item("Language", &ui_language, 1, 0, DEVICE_LANG_COUNT - 1,
                                                    cb_lang_sync, cb_lang_confirm, gear_icon);
    astra_slider_set_formatter(lang, fmt_language);
    astra_slider_set_wrap(lang, true);
    astra_item_set_tone(lang, ASTRA_TONE_AMBER);
    reg_label(lang, "界面语言", "Language");
    astra_push_item_to_list(sys_menu, lang);
  }

  /* 6. Standby Dashboard */
  astra_list_item_t *stby = astra_new_button_item("Standby View", cb_enter_standby, power_icon);
  astra_item_set_tone(stby, ASTRA_TONE_SLATE);
  reg_label(stby, "待机仪表盘", "Standby View");
  astra_push_item_to_list(root, stby);

  sync_ui_language();
}

/* ---------- Public C Interface (app/ui.h) ---------- */

void ui_init(void)
{
  astra_reset_pools();
  reset_standby_rolls();
  reset_system_rolls();
  ev_head = ev_tail = 0U;
  prep_buf = 0U;
  prep_ready = false;
  init_palette();
  astra_ui_driver_init();
  refresh_dynamic_badges();
  build_menu_tree();
  astra_init_core();

  /* Boot directly into Astra UI Lite with smooth entrance fan-out & welcome Info Bar. */
  in_astra = false;
  ad_astra();

  fps_since = HAL_GetTick();
  last_render = fps_since;
  last_activity_at = fps_since;
  auto_standby_active = false;
  started = true;
}

bool ui_post_event(ui_event_t event)
{
  if (!started) return false;
  const uint8_t next = (uint8_t)((ev_head + 1U) % UI_EVENT_QUEUE_SIZE);
  if (next == ev_tail) return false;
  event_queue[ev_head] = event;
  ev_head = next;
  input_pending = true;
  return true;
}

bool ui_is_busy(void)
{
  if (ev_head != ev_tail || benchmark_full || benchmark_interlaced) return true;
  if (flushing)
  {
    /* Stay awake only when CPU needs to render next strip or submit a ready strip to DMA. */
    return !prep_ready || !tft_dma_busy();
  }
  return false;
}

static void ui_drain_events(void)
{
  while (ev_tail != ev_head)
  {
    const ui_event_t ev = event_queue[ev_tail];
    ev_tail = (uint8_t)((ev_tail + 1U) % UI_EVENT_QUEUE_SIZE);
    ui_input(ev);
  }
}

void ui_input(ui_event_t event)
{
  if (!started) return;
  input_pending = true;
  last_activity_at = HAL_GetTick();

  if (astra_dialog_is_open())
  {
    switch (event)
    {
      case UI_PREVIOUS:
        device_play_ui_tick(DEVICE_TICK_STEP);
        astra_dialog_input(ASTRA_DIALOG_PREV);
        break;
      case UI_NEXT:
        device_play_ui_tick(DEVICE_TICK_STEP);
        astra_dialog_input(ASTRA_DIALOG_NEXT);
        break;
      case UI_ENTER:
        device_play_ui_tick(DEVICE_TICK_OK);
        astra_dialog_input(ASTRA_DIALOG_ENTER);
        break;
      case UI_BACK:
      case UI_HOME:
        device_play_ui_tick(DEVICE_TICK_BACK);
        astra_dialog_input(ASTRA_DIALOG_BACK);
        break;
    }
    return;
  }

  if (!in_astra)
  {
    if (auto_standby_active)
    {
      /* Wake seamlessly right back to previous menu/page on any interaction. */
      auto_standby_active = false;
      in_astra = true;
      device_play_ui_tick(DEVICE_TICK_OK);
      return;
    }
    /* Manual standby: any interaction wakes cleanly back into Astra UI Lite. */
    device_play_ui_tick(DEVICE_TICK_OK);
    ad_astra();
    return;
  }

  if (event == UI_HOME)
  {
    device_play_ui_tick(DEVICE_TICK_BACK);
    if (benchmark_interlaced || benchmark_full)
    {
      benchmark_interlaced = false;
      benchmark_full = false;
      flushing = false;
      prep_ready = false;
      displayed_valid = false;
    }
    astra_selector_go_root();
    return;
  }

  if (astra_is_in_user_item())
  {
    if (event == UI_BACK)
    {
      device_play_ui_tick(DEVICE_TICK_BACK);
      if (benchmark_interlaced)
      {
        benchmark_interlaced = false;
        flushing = false;
        prep_ready = false;
        displayed_valid = false;
      }
      astra_selector_exit_current_item();
    }
    else if (active_user_input != NULL && astra_exit_animation_finished)
    {
      if (active_user_input != user_piano_input)
        device_play_ui_tick(event == UI_ENTER ? DEVICE_TICK_OK : DEVICE_TICK_STEP);
      active_user_input(event);
    }
    return;
  }

  astra_slider_hit_limit = false;
  switch (event)
  {
    case UI_NEXT:
      astra_selector_go_next_item();
      device_play_ui_tick(astra_slider_hit_limit ? DEVICE_TICK_LIMIT : DEVICE_TICK_STEP);
      break;
    case UI_PREVIOUS:
      astra_selector_go_prev_item();
      device_play_ui_tick(astra_slider_hit_limit ? DEVICE_TICK_LIMIT : DEVICE_TICK_STEP);
      break;
    case UI_ENTER:
      device_play_ui_tick(DEVICE_TICK_OK);
      astra_selector_jump_to_selected_item();
      break;
    case UI_BACK:
      device_play_ui_tick(DEVICE_TICK_BACK);
      astra_selector_exit_current_item();
      break;
    case UI_HOME:
      break;
  }
}

void ui_poll(uint32_t now, bool display_available)
{
  ui_drain_events();

  const uint32_t meter_elapsed = now - fps_since;
  if (meter_elapsed >= 1000U)
  {
    current_fps = (updated_frames * 1000U + meter_elapsed / 2U) / meter_elapsed;
    updated_frames = 0U;
    fps_since = now;
  }

  if (!started || !display_available)
  {
    displayed_valid = false;
    flushing = false;
    prep_ready = false;
    return;
  }

  if (flushing)
  {
    flush_strip();
    return;
  }

  const uint32_t elapsed = now - last_render;
  const bool in_benchmark = (benchmark_full || benchmark_interlaced) && astra_exit_animation_finished;

  /* Auto-enter Standby Dashboard after idle timeout when not benchmarking, editing, or in dialog. */
  const uint32_t idle_ms = device_auto_standby_ms();
  if (in_astra && idle_ms > 0U && !in_benchmark && !astra_is_editing_slider()
      && !astra_dialog_is_open()
      && astra_exit_animation_finished && (now - last_activity_at >= idle_ms))
  {
    in_astra = false;
    auto_standby_active = true;
    reset_standby_rolls();
    input_pending = true;
  }

  const bool animating = astra_is_animating();
  const bool need_live = !in_astra || astra_is_in_user_item();

  if (!in_benchmark)
  {
    const bool redraw_input = input_pending && elapsed >= INPUT_RENDER_MIN_MS;
    if (!redraw_input)
    {
      if (animating)
      {
        if (elapsed < RENDER_INTERVAL_MS) return;
      }
      else if (need_live)
      {
        if (elapsed < LIVE_REFRESH_MS) return;
      }
      else
      {
        if (elapsed < LIVE_REFRESH_MS) return;
      }
    }
  }

  astra_set_frame_dt(elapsed);
  last_render = now;
  input_pending = false;

  refresh_dynamic_badges();
  oled_clear_buffer();

  if (in_astra)
    astra_ui_main_core();
  else
    draw_standby_dashboard();

  if (!in_benchmark)
    astra_ui_widget_core();

  start_flush();
}
