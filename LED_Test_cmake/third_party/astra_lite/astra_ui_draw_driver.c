//
// Astra UI Lite draw driver implementation for 240x135 TFT + U8g2 1-bit canvas.
//

#include "astra_ui_draw_driver.h"
#include "ext_font.h"

#include <string.h>

enum {
  ASTRA_TILE_ROWS = (OLED_HEIGHT + 7U) / 8U,
  ASTRA_FRAME_BYTES = OLED_WIDTH * ASTRA_TILE_ROWS,
  ASTRA_COLOR_WIDTH = 8U,
  ASTRA_COLOR_CELL_ROWS = 4U,
  ASTRA_COLOR_COLUMNS = OLED_WIDTH / ASTRA_COLOR_WIDTH,
  ASTRA_COLOR_ROWS = (OLED_HEIGHT + ASTRA_COLOR_CELL_ROWS - 1U) / ASTRA_COLOR_CELL_ROWS,
};

u8g2_t astra_u8g2;

static uint8_t canvas_buf[ASTRA_FRAME_BYTES];
static uint8_t color_buf[ASTRA_COLOR_ROWS * ASTRA_COLOR_COLUMNS];

static int16_t clamp_i16(int16_t v, int16_t lo, int16_t hi)
{
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

void astra_ui_driver_init(void)
{
  static u8x8_display_info_t display_info;
  memset(&display_info, 0, sizeof(display_info));
  display_info.tile_width = OLED_WIDTH / 8U;
  display_info.tile_height = ASTRA_TILE_ROWS;
  display_info.pixel_width = OLED_WIDTH;
  display_info.pixel_height = OLED_HEIGHT;
  astra_u8g2.u8x8.display_info = &display_info;
  u8g2_SetupBuffer(&astra_u8g2, canvas_buf, ASTRA_TILE_ROWS, u8g2_ll_hvline_vertical_top_lsb, U8G2_R0);
  u8g2_SetFontMode(&astra_u8g2, 1);
  u8g2_SetBitmapMode(&astra_u8g2, 1);
  u8g2_SetFontDirection(&astra_u8g2, 0);
  u8g2_SetFont(&astra_u8g2, u8g2_font_my_chinese);
  astra_driver_clear_canvas();
}

void astra_driver_clear_canvas(void)
{
  u8g2_ClearBuffer(&astra_u8g2);
  memset(color_buf, ASTRA_TONE_NEUTRAL, sizeof(color_buf));
}

void astra_driver_set_accent(int16_t x, int16_t y, int16_t w, int16_t h, astra_tone_t tone)
{
  if (w <= 0 || h <= 0) return;
  const int16_t left = clamp_i16(x, 0, OLED_WIDTH);
  const int16_t right = clamp_i16((int16_t)(x + w), 0, OLED_WIDTH);
  const int16_t top = clamp_i16(y, 0, OLED_HEIGHT);
  const int16_t bottom = clamp_i16((int16_t)(y + h), 0, OLED_HEIGHT);
  if (left >= right || top >= bottom) return;

  const unsigned first_col = (unsigned)left / ASTRA_COLOR_WIDTH;
  const unsigned last_col = (unsigned)(right - 1) / ASTRA_COLOR_WIDTH;
  const unsigned first_row = (unsigned)top / ASTRA_COLOR_CELL_ROWS;
  const unsigned last_row = (unsigned)(bottom - 1) / ASTRA_COLOR_CELL_ROWS;
  for (unsigned row = first_row; row <= last_row; ++row)
  {
    memset(color_buf + row * ASTRA_COLOR_COLUMNS + first_col, (uint8_t)tone, last_col - first_col + 1U);
  }
}

uint8_t *astra_driver_canvas_buffer(void)
{
  return canvas_buf;
}

uint8_t *astra_driver_color_buffer(void)
{
  return color_buf;
}

void astra_drv_draw_pixel(int16_t x, int16_t y)
{
  if (x < 0 || x >= OLED_WIDTH || y < 0 || y >= OLED_HEIGHT) return;
  u8g2_DrawPixel(&astra_u8g2, (u8g2_uint_t)x, (u8g2_uint_t)y);
}

void astra_drv_draw_circle(int16_t x, int16_t y, int16_t r)
{
  if (r <= 0) return;
  if (x + r < 0 || x - r >= OLED_WIDTH || y + r < 0 || y - r >= OLED_HEIGHT) return;
  u8g2_DrawCircle(&astra_u8g2, (u8g2_uint_t)x, (u8g2_uint_t)y, (u8g2_uint_t)r, U8G2_DRAW_ALL);
}

void astra_drv_draw_disc(int16_t x, int16_t y, int16_t r)
{
  if (r <= 0) return;
  if (x + r < 0 || x - r >= OLED_WIDTH || y + r < 0 || y - r >= OLED_HEIGHT) return;
  u8g2_DrawDisc(&astra_u8g2, (u8g2_uint_t)x, (u8g2_uint_t)y, (u8g2_uint_t)r, U8G2_DRAW_ALL);
}

void astra_drv_draw_pill_box(int16_t x, int16_t cy, int16_t w, int16_t r)
{
  if (r <= 0 || w < 2 * r + 1) return;
  if (x + w <= 0 || x >= OLED_WIDTH || cy + r < 0 || cy - r >= OLED_HEIGHT) return;
  const int16_t lx = (int16_t)(x + r);
  const int16_t rx = (int16_t)(x + w - 1 - r);
  u8g2_DrawDisc(&astra_u8g2, (u8g2_uint_t)lx, (u8g2_uint_t)cy, (u8g2_uint_t)r,
                U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_LOWER_LEFT);
  u8g2_DrawDisc(&astra_u8g2, (u8g2_uint_t)rx, (u8g2_uint_t)cy, (u8g2_uint_t)r,
                U8G2_DRAW_UPPER_RIGHT | U8G2_DRAW_LOWER_RIGHT);
  astra_drv_draw_box(lx, (int16_t)(cy - r), (int16_t)(rx - lx + 1), (int16_t)(2 * r + 1));
}

void astra_drv_draw_pill_frame(int16_t x, int16_t cy, int16_t w, int16_t r)
{
  if (r <= 0 || w < 2 * r + 1) return;
  if (x + w <= 0 || x >= OLED_WIDTH || cy + r < 0 || cy - r >= OLED_HEIGHT) return;
  const int16_t lx = (int16_t)(x + r);
  const int16_t rx = (int16_t)(x + w - 1 - r);
  u8g2_DrawCircle(&astra_u8g2, (u8g2_uint_t)lx, (u8g2_uint_t)cy, (u8g2_uint_t)r,
                  U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_LOWER_LEFT);
  u8g2_DrawCircle(&astra_u8g2, (u8g2_uint_t)rx, (u8g2_uint_t)cy, (u8g2_uint_t)r,
                  U8G2_DRAW_UPPER_RIGHT | U8G2_DRAW_LOWER_RIGHT);
  astra_drv_draw_h_line(lx, (int16_t)(cy - r), (int16_t)(rx - lx + 1));
  astra_drv_draw_h_line(lx, (int16_t)(cy + r), (int16_t)(rx - lx + 1));
}

void astra_drv_draw_box(int16_t x, int16_t y, int16_t w, int16_t h)
{
  if (w <= 0 || h <= 0) return;
  const int16_t x0 = clamp_i16(x, 0, OLED_WIDTH);
  const int16_t y0 = clamp_i16(y, 0, OLED_HEIGHT);
  const int16_t x1 = clamp_i16((int16_t)(x + w), 0, OLED_WIDTH);
  const int16_t y1 = clamp_i16((int16_t)(y + h), 0, OLED_HEIGHT);
  if (x0 >= x1 || y0 >= y1) return;
  u8g2_DrawBox(&astra_u8g2, (u8g2_uint_t)x0, (u8g2_uint_t)y0, (u8g2_uint_t)(x1 - x0), (u8g2_uint_t)(y1 - y0));
}

void astra_drv_draw_r_box(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r)
{
  if (w < 2 || h < 2) return;
  if (x + w <= 0 || x >= OLED_WIDTH || y + h <= 0 || y >= OLED_HEIGHT) return;
  int16_t max_r = (w < h ? w : h) / 2;
  if (max_r > 0 && max_r * 2 >= (w < h ? w : h)) --max_r;
  if (r < 0) r = 0;
  if (r > max_r) r = max_r;
  if (r == 0)
  {
    astra_drv_draw_box(x, y, w, h);
    return;
  }
  u8g2_DrawRBox(&astra_u8g2, (u8g2_uint_t)x, (u8g2_uint_t)y, (u8g2_uint_t)w, (u8g2_uint_t)h, (u8g2_uint_t)r);
}

void astra_drv_draw_frame(int16_t x, int16_t y, int16_t w, int16_t h)
{
  if (w <= 0 || h <= 0) return;
  if (x + w <= 0 || x >= OLED_WIDTH || y + h <= 0 || y >= OLED_HEIGHT) return;
  u8g2_DrawFrame(&astra_u8g2, (u8g2_uint_t)x, (u8g2_uint_t)y, (u8g2_uint_t)w, (u8g2_uint_t)h);
}

void astra_drv_draw_r_frame(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r)
{
  if (w < 2 || h < 2) return;
  if (x + w <= 0 || x >= OLED_WIDTH || y + h <= 0 || y >= OLED_HEIGHT) return;
  int16_t max_r = (w < h ? w : h) / 2;
  if (max_r > 0 && max_r * 2 >= (w < h ? w : h)) --max_r;
  if (r < 0) r = 0;
  if (r > max_r) r = max_r;
  if (r == 0)
  {
    astra_drv_draw_frame(x, y, w, h);
    return;
  }
  u8g2_DrawRFrame(&astra_u8g2, (u8g2_uint_t)x, (u8g2_uint_t)y, (u8g2_uint_t)w, (u8g2_uint_t)h, (u8g2_uint_t)r);
}

void astra_drv_draw_h_line(int16_t x, int16_t y, int16_t l)
{
  if (l <= 0 || y < 0 || y >= OLED_HEIGHT) return;
  const int16_t x0 = clamp_i16(x, 0, OLED_WIDTH);
  const int16_t x1 = clamp_i16((int16_t)(x + l), 0, OLED_WIDTH);
  if (x0 >= x1) return;
  u8g2_DrawHLine(&astra_u8g2, (u8g2_uint_t)x0, (u8g2_uint_t)y, (u8g2_uint_t)(x1 - x0));
}

void astra_drv_draw_v_line(int16_t x, int16_t y, int16_t h)
{
  if (h <= 0 || x < 0 || x >= OLED_WIDTH) return;
  const int16_t y0 = clamp_i16(y, 0, OLED_HEIGHT);
  const int16_t y1 = clamp_i16((int16_t)(y + h), 0, OLED_HEIGHT);
  if (y0 >= y1) return;
  u8g2_DrawVLine(&astra_u8g2, (u8g2_uint_t)x, (u8g2_uint_t)y0, (u8g2_uint_t)(y1 - y0));
}

void astra_drv_draw_line(int16_t x1, int16_t y1, int16_t x2, int16_t y2)
{
  u8g2_DrawLine(&astra_u8g2, (u8g2_uint_t)x1, (u8g2_uint_t)y1, (u8g2_uint_t)x2, (u8g2_uint_t)y2);
}

void astra_drv_draw_h_dotted_line(int16_t x, int16_t y, int16_t l)
{
  for (int16_t i = 0; i < l; i += 2) astra_drv_draw_pixel((int16_t)(x + i), y);
}

void astra_drv_draw_v_dotted_line(int16_t x, int16_t y, int16_t h)
{
  for (int16_t i = 0; i < h; i += 2) astra_drv_draw_pixel(x, (int16_t)(y + i));
}

void astra_drv_draw_bmp(int16_t x, int16_t y, int16_t w, int16_t h, const uint8_t *bitmap)
{
  if (w <= 0 || h <= 0 || bitmap == NULL) return;
  u8g2_DrawXBM(&astra_u8g2, (u8g2_uint_t)x, (u8g2_uint_t)y, (u8g2_uint_t)w, (u8g2_uint_t)h, bitmap);
}

static uint32_t utf8_next_cp(const char **p)
{
  const uint8_t *s = (const uint8_t *)(*p);
  const uint8_t c0 = s[0];
  if (c0 == 0U) return 0U;
  if (c0 < 0x80U)
  {
    *p += 1;
    return c0;
  }
  if ((c0 & 0xE0U) == 0xC0U && (s[1] & 0xC0U) == 0x80U)
  {
    *p += 2;
    return ((uint32_t)(c0 & 0x1FU) << 6U) | (uint32_t)(s[1] & 0x3FU);
  }
  if ((c0 & 0xF0U) == 0xE0U && (s[1] & 0xC0U) == 0x80U && (s[2] & 0xC0U) == 0x80U)
  {
    *p += 3;
    return ((uint32_t)(c0 & 0x0FU) << 12U) | ((uint32_t)(s[1] & 0x3FU) << 6U) | (uint32_t)(s[2] & 0x3FU);
  }
  *p += 1;
  return '?';
}

static uint16_t map_cjk_punct(uint32_t cp)
{
  switch (cp)
  {
    case 0xFF0CU: return ',';  /* ， */
    case 0x3002U: return '.';  /* 。 */
    case 0xFF1AU: return ':';  /* ： */
    case 0xFF01U: return '!';  /* ！ */
    case 0xFF1FU: return '?';  /* ？ */
    case 0xFF08U: return '(';  /* （ */
    case 0xFF09U: return ')';  /* ） */
    case 0x3010U: return '[';  /* 【 */
    case 0x3011U: return ']';  /* 】 */
    case 0x3001U: return '/';  /* 、 */
    case 0x00B7U: return '.';  /* · */
    case 0x2014U: return '-';  /* — */
    default:      return 0U;
  }
}

int16_t astra_drv_utf8_width(const char *str)
{
  if (str == NULL) return 0;
  int16_t width = 0;
  const char *p = str;
  while (*p != '\0')
  {
    const uint32_t cp = utf8_next_cp(&p);
    if (cp == 0U) break;
    if (cp < 0x80U)
    {
      char tmp[2] = { (char)cp, '\0' };
      width = (int16_t)(width + (int16_t)u8g2_GetStrWidth(&astra_u8g2, tmp));
    }
    else
    {
      const uint16_t punct = map_cjk_punct(cp);
      if (punct != 0U)
      {
        char tmp[2] = { (char)punct, '\0' };
        width = (int16_t)(width + (int16_t)u8g2_GetStrWidth(&astra_u8g2, tmp));
      }
      else
      {
        width = (int16_t)(width + (int16_t)ext_font_width());
      }
    }
  }
  return width;
}

void astra_drv_draw_str(int16_t x, int16_t y, const char *str)
{
  astra_drv_draw_utf8(x, y, str);
}

void astra_drv_draw_utf8(int16_t x, int16_t y, const char *str)
{
  if (str == NULL) return;
  int16_t cur_x = x;
  const char *p = str;
  const int16_t fw = (int16_t)ext_font_width();
  const int16_t fh = (int16_t)ext_font_height();
  const int16_t fa = (int16_t)ext_font_ascent();
  const uint8_t stride = ext_font_stride();
  while (*p != '\0')
  {
    const uint32_t cp = utf8_next_cp(&p);
    if (cp == 0U) break;
    if (cp < 0x80U)
    {
      const u8g2_uint_t adv = u8g2_DrawGlyph(&astra_u8g2, (u8g2_uint_t)cur_x, (u8g2_uint_t)y, (uint16_t)cp);
      cur_x = (int16_t)(cur_x + (int16_t)adv);
      continue;
    }
    const uint16_t punct = map_cjk_punct(cp);
    if (punct != 0U)
    {
      const u8g2_uint_t adv = u8g2_DrawGlyph(&astra_u8g2, (u8g2_uint_t)cur_x, (u8g2_uint_t)y, punct);
      cur_x = (int16_t)(cur_x + (int16_t)adv);
      continue;
    }

    const uint8_t *bmp = ext_font_get_glyph(cp);
    if (bmp != NULL)
    {
      const int16_t top_y = (int16_t)(y - fa);
      for (int16_t row = 0; row < fh; ++row)
      {
        const int16_t py = (int16_t)(top_y + row);
        if (py < 0 || py >= OLED_HEIGHT) continue;
        const uint8_t *rptr = bmp + (unsigned)row * stride;
        for (int16_t col = 0; col < fw; ++col)
        {
          if ((rptr[(unsigned)col >> 3U] & (0x80U >> ((unsigned)col & 7U))) != 0U)
          {
            const int16_t px = (int16_t)(cur_x + col);
            if (px >= 0 && px < OLED_WIDTH)
              u8g2_DrawPixel(&astra_u8g2, (u8g2_uint_t)px, (u8g2_uint_t)py);
          }
        }
      }
    }
    else
    {
      /* Missing glyph fallback box */
      astra_drv_draw_frame((int16_t)(cur_x + 2), (int16_t)(y - 12), 12, 12);
    }
    cur_x = (int16_t)(cur_x + fw);
  }
}
