#include "ui.h"
#include "ui_lab.h"
#include "console.h"
#include "device.h"
#include "tft_test.h"
#include "uart_debug.h"
#include "astra/ui/launcher.h"
#include "u8g2.h"
#include "stm32c5xx.h"
#include "stm32c5xx_hal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

constexpr unsigned tile_rows = (LCD_HEIGHT + 7U) / 8U;
constexpr unsigned frame_bytes = LCD_WIDTH * tile_rows;
constexpr unsigned strip_rows = 4;
constexpr unsigned render_interval_ms = 20;
constexpr unsigned input_render_min_ms = 10;
constexpr unsigned margin = 10;
constexpr unsigned header_line = 24;
constexpr unsigned fps_column = 152;
constexpr unsigned footer_line = 116;
constexpr unsigned controls_top = 27;
constexpr unsigned home_icon_top = 34;
constexpr unsigned transition_top = 28;
constexpr unsigned transition_ms = 190;
constexpr unsigned color_width = 8;
constexpr unsigned color_columns = LCD_WIDTH / color_width;
constexpr unsigned color_rows = (LCD_HEIGHT + strip_rows - 1U) / strip_rows;
constexpr uint16_t background = 0x0843;
enum Tone : uint8_t { neutral, blue, mint, amber, rose, slate, test_red, test_green, test_blue, test_white, gray_base };
constexpr unsigned gray_steps = 15;

constexpr auto make_palette()
{
  std::array<uint16_t, gray_base + gray_steps> palette{
    0xEFFF, 0x7DDF, 0x6F58, 0xFDF2, 0xFCB7, 0x94D3, 0xF800, 0x07E0, 0x001F, 0xFFFF
  };
  for (unsigned i = 0; i < gray_steps; ++i)
  {
    const unsigned v = 255U * i / (gray_steps - 1U);
    palette[gray_base + i] = ((v >> 3U) << 11U) | ((v >> 2U) << 5U) | (v >> 3U);
  }
  return palette;
}

constexpr auto foreground = make_palette();
/* 首页入口：前四项共用磁贴，后三项沿用 Astra 列表 */
enum HomeItem : unsigned {
  home_uart, home_periph, home_system, home_tests, home_theme, home_scope, home_timer, home_count
};
constexpr unsigned home_slots = 4;        // 一屏显示的磁贴数
constexpr unsigned home_slot_step = 60;   // 磁贴间距 = 40 图标 + 20 边距
constexpr unsigned home_margin_x = 10;    // 第一个磁贴的左边距
constexpr unsigned home_name_line = 92;   // 选中项名称的基线

/* Theme 入口：四套可切换的调色板，每个入口一种颜色 */
uint8_t theme_index;
constexpr unsigned theme_count = 4;
constexpr std::array<std::array<Tone, home_count>, theme_count> theme_palettes{{
  {blue, mint, amber, rose, mint, blue, amber},
  {mint, amber, rose, blue, amber, mint, blue},
  {amber, rose, blue, mint, rose, amber, mint},
  {rose, blue, mint, amber, blue, rose, amber},
}};

/* Scope 入口：滚动波形 */
constexpr unsigned scope_points = 60;
uint8_t scope[scope_points];
unsigned scope_head;
uint32_t scope_at;

/* Timer 入口：秒表 */
bool timer_running;
uint32_t timer_elapsed, timer_started_at;

uint8_t canvas[frame_bytes];
uint8_t displayed[frame_bytes];
uint8_t colors[color_rows * color_columns];
uint8_t displayed_colors[color_rows * color_columns];
uint8_t outgoing[frame_bytes];
uint8_t outgoing_colors[color_rows * color_columns];
uint32_t transition_started;
enum class Slide { none, enter, back };
Slide slide;
alignas(uint32_t) uint8_t strip[LCD_WIDTH * strip_rows * 2U];
u8g2_t graphics;
bool displayed_valid, flushing, input_pending;
unsigned next_y, next_x;
uint32_t last_render, fps_since;
unsigned updated_frames, current_fps;
bool content_written;

/* —— 自绘页面的周期动画 —— */
uint32_t bar_since;            // 条形图基准时刻
uint32_t bar_elapsed;          // 暂停时冻结的经过时间
bool bar_paused;               // 进度/条形图暂停标志
bool bar_tick_init;            // 首次进入动画页时把时间基准对齐到当前时刻
constexpr uint32_t bar_period_ms = 2400;
constexpr uint32_t progress_step_ms = 40;  // 进度条每 tick 前进 1%
uint32_t progress_at;

/* 暂停 / 继续：冻结或续接条形图计时 */
void toggle_pause(uint32_t now)
{
  if (bar_paused)
  {
    bar_since = now - bar_elapsed;
    bar_paused = false;
  }
  else
  {
    bar_elapsed = now - bar_since;
    bar_paused = true;
  }
}

u8g2_uint_t coordinate(float value)
{
  return static_cast<u8g2_uint_t>(static_cast<int>(value));
}

void accent(int x, int y, int width, int height, Tone tone)
{
  const int left = std::clamp(x, 0, static_cast<int>(LCD_WIDTH));
  const int right = std::clamp(x + width, 0, static_cast<int>(LCD_WIDTH));
  const int top = std::clamp(y, 0, static_cast<int>(LCD_HEIGHT));
  const int bottom = std::clamp(y + height, 0, static_cast<int>(LCD_HEIGHT));
  if (left >= right || top >= bottom)
  {
    return;
  }
  const unsigned first_column = left / color_width;
  const unsigned last_column = (right - 1U) / color_width;
  for (unsigned row = top / strip_rows; row <= (bottom - 1U) / strip_rows; ++row)
  {
    std::memset(colors + row * color_columns + first_column, tone, last_column - first_column + 1U);
  }
}

void start_flush()
{
  next_x = 0;
  next_y = 0;
  flushing = true;
  content_written = false;
}

void flush_strip()
{
  while (next_y < LCD_HEIGHT)
  {
    const unsigned count = std::min<unsigned>(strip_rows, LCD_HEIGHT - next_y);
    const unsigned mask = ((1U << count) - 1U) << (next_y % 8U);
    const unsigned tile_offset = (next_y / 8U) * LCD_WIDTH;
    const unsigned color_offset = (next_y / strip_rows) * color_columns;
    const auto changed = [&](unsigned cell) {
      const bool retint = colors[color_offset + cell] != displayed_colors[color_offset + cell];
      const unsigned start = tile_offset + cell * color_width;
      for (unsigned x = start; x < start + color_width; ++x)
      {
        if (((canvas[x] ^ displayed[x]) & mask) != 0U || (retint && (canvas[x] & mask) != 0U))
          return true;
      }
      return false;
    };

    unsigned first_cell = next_x, end_cell = color_columns;
    if (displayed_valid)
    {
      while (first_cell < color_columns && !changed(first_cell)) ++first_cell;
      end_cell = first_cell;
      for (unsigned cell = first_cell; cell < color_columns; ++cell)
      {
        if (changed(cell)) end_cell = cell + 1U;
        if (cell >= end_cell + 1U) break;
      }
    }
    if (first_cell >= color_columns)
    {
      next_y += count;
      next_x = 0;
      continue;
    }

    const unsigned first = first_cell * color_width;
    const unsigned end = end_cell * color_width;
    unsigned offset = 0;
    for (unsigned y = next_y; y < next_y + count; ++y)
    {
      for (unsigned x = first; x < end; ++x)
      {
        const uint16_t color = canvas[tile_offset + x] & (1U << (y % 8U))
            ? foreground[colors[color_offset + x / color_width]] : background;
        strip[offset++] = static_cast<uint8_t>(color >> 8U);
        strip[offset++] = static_cast<uint8_t>(color);
      }
    }

    if (!tft_write_rgb565(first, next_y, end - first, count, strip))
    {
      flushing = false;
      displayed_valid = false;
      console_report("TFT UI: refresh failed");
      return;
    }

    // Keep the pixel cache in sync so navigation can replace an unfinished frame.
    for (unsigned x = first; x < end; ++x)
    {
      const unsigned index = tile_offset + x;
      displayed[index] = (displayed[index] & ~mask) | (canvas[index] & mask);
    }
    std::memcpy(displayed_colors + color_offset + first_cell, colors + color_offset + first_cell,
                end_cell - first_cell);
    content_written |= next_y >= header_line || first < fps_column;
    next_x = end_cell;
    return;
  }
  displayed_valid = true;
  flushing = false;
  if (content_written) ++updated_frames;
}

void begin_slide(uint32_t now, Slide direction)
{
  if (!displayed_valid)
  {
    return;
  }

  std::memcpy(outgoing, displayed, sizeof(outgoing));
  std::memcpy(outgoing_colors, displayed_colors, sizeof(outgoing_colors));
  transition_started = now;
  slide = direction;
  flushing = false;
}

void slide_row(uint8_t *row, const uint8_t *old_row, unsigned width, unsigned offset, uint8_t mask)
{
  uint8_t result[LCD_WIDTH];
  if (slide == Slide::enter)
  {
    std::memcpy(result, old_row + width - offset, offset);
    std::memcpy(result + offset, row, width - offset);
  }
  else
  {
    std::memcpy(result, row + offset, width - offset);
    std::memcpy(result + width - offset, old_row, offset);
  }

  if (mask == 0xFFU)
  {
    std::memcpy(row, result, width);
    return;
  }
  for (unsigned x = 0; x < width; ++x)
  {
    row[x] = (row[x] & ~mask) | (result[x] & mask);
  }
}

void compose_slide(uint32_t now)
{
  if (slide == Slide::none)
  {
    return;
  }
  const uint32_t elapsed = now - transition_started;
  if (elapsed >= transition_ms)
  {
    slide = Slide::none;
    return;
  }

  const unsigned remaining = transition_ms - elapsed;
  const unsigned cells = color_columns * remaining * remaining / (transition_ms * transition_ms);
  if (cells == 0U)
  {
    slide = Slide::none;
    return;
  }

  // Shift only the page body. Color cells and bitmap columns move together.
  for (unsigned row = transition_top / 8U; row < (footer_line + 7U) / 8U; ++row)
  {
    const unsigned y = row * 8U;
    const unsigned first = std::max(y, transition_top) - y;
    const unsigned last = std::min(y + 8U, footer_line) - y;
    const uint8_t mask = (1U << last) - (1U << first);
    const unsigned offset = row * LCD_WIDTH;
    slide_row(canvas + offset, outgoing + offset, LCD_WIDTH, cells * color_width, mask);
  }

  for (unsigned row = transition_top / strip_rows; row < footer_line / strip_rows; ++row)
  {
    const unsigned offset = row * color_columns;
    slide_row(colors + offset, outgoing_colors + offset, color_columns, cells, 0xFF);
  }
}

class C5Canvas final : public HAL
{
public:
  void init() override
  {
    static u8x8_display_info_t display_info;
    display_info.tile_width = LCD_WIDTH / 8U;
    display_info.tile_height = tile_rows;
    display_info.pixel_width = LCD_WIDTH;
    display_info.pixel_height = LCD_HEIGHT;
    graphics.u8x8.display_info = &display_info;
    u8g2_SetupBuffer(&graphics, canvas, tile_rows, u8g2_ll_hvline_vertical_top_lsb, U8G2_R0);
    u8g2_SetFontMode(&graphics, 1);
    u8g2_SetBitmapMode(&graphics, 1);
    _setFont(u8g2_font_8x13_mr);
    config.screenWeight = LCD_WIDTH;
    config.screenHeight = LCD_HEIGHT;
  }

  void *_getCanvasBuffer() override { return canvas; }
  unsigned char _getBufferTileHeight() override { return tile_rows; }
  unsigned char _getBufferTileWidth() override { return LCD_WIDTH / 8U; }
  void _canvasClear() override { u8g2_ClearBuffer(&graphics); }
  unsigned long _millis() override { return HAL_GetTick(); }
  unsigned long _getTick() override { return HAL_GetTick(); }
  void _setFont(const unsigned char *font) override { u8g2_SetFont(&graphics, font); }
  unsigned char _getFontWidth(std::string &value) override
  {
    return std::min<unsigned>(u8g2_GetUTF8Width(&graphics, value.c_str()), 255U);
  }
  unsigned char _getFontHeight() override { return u8g2_GetAscent(&graphics); }
  void _setDrawType(unsigned char color) override { u8g2_SetDrawColor(&graphics, color); }
  void _drawPixel(float x, float y) override
  {
    u8g2_DrawPixel(&graphics, coordinate(x), coordinate(y));
  }
  void _drawEnglish(float x, float y, const std::string &value) override
  {
    u8g2_DrawStr(&graphics, coordinate(x), coordinate(y), value.c_str());
  }
  void _drawChinese(float x, float y, const std::string &value) override
  {
    u8g2_DrawUTF8(&graphics, coordinate(x), coordinate(y), value.c_str());
  }
  void _drawVLine(float x, float y, float h) override
  {
    if (h >= 1) u8g2_DrawVLine(&graphics, coordinate(x), coordinate(y), coordinate(h));
  }
  void _drawHLine(float x, float y, float w) override
  {
    if (w >= 1) u8g2_DrawHLine(&graphics, coordinate(x), coordinate(y), coordinate(w));
  }
  void _drawVDottedLine(float x, float y, float h) override
  {
    for (int i = 0; i < h; i += 2) _drawPixel(x, y + i);
  }
  void _drawHDottedLine(float x, float y, float w) override
  {
    for (int i = 0; i < w; i += 2) _drawPixel(x + i, y);
  }
  void _drawBMP(float x, float y, float w, float h, const unsigned char *bitmap) override
  {
    if (w >= 1 && h >= 1) u8g2_DrawXBM(&graphics, coordinate(x), coordinate(y), coordinate(w), coordinate(h), bitmap);
  }
  void _drawBox(float x, float y, float w, float h) override
  {
    if (w >= 1 && h >= 1) u8g2_DrawBox(&graphics, coordinate(x), coordinate(y), coordinate(w), coordinate(h));
  }
  void _drawFrame(float x, float y, float w, float h) override
  {
    if (w >= 1 && h >= 1) u8g2_DrawFrame(&graphics, coordinate(x), coordinate(y), coordinate(w), coordinate(h));
  }
  void _drawRBox(float x, float y, float w, float h, float radius) override
  {
    if (w >= 2 && h >= 2)
      u8g2_DrawRBox(&graphics, coordinate(x), coordinate(y), coordinate(w), coordinate(h),
                   coordinate(std::min(radius, (std::min(w, h) - 1) / 2)));
  }
  void _drawRFrame(float x, float y, float w, float h, float radius) override
  {
    if (w >= 2 && h >= 2)
      u8g2_DrawRFrame(&graphics, coordinate(x), coordinate(y), coordinate(w), coordinate(h),
                     coordinate(std::min(radius, (std::min(w, h) - 1) / 2)));
  }
};

C5Canvas platform;
astra::Launcher launcher;
astra::Tile *home;
astra::List *controls;
astra::List *uart_menu;
enum class Detail {
  none, system, adc, pwm, duty, uart_setup, uart_baud, uart_format, uart_traffic,
  buzzer, buzzer_tone, buzzer_volume, rgb, rgb_brightness, tests, theme, scope, timer
};
Detail detail;


ui_lab::State lab;
unsigned uart_port, uart_row, uart_choice, pwm_row;
bool started, uart_busy;
unsigned buzzer_row, rgb_row, selected_tone;
uint8_t selected_level;

void text(unsigned x, unsigned y, const char *line)
{
  u8g2_DrawStr(&graphics, x, y, line);
}

void right_text(unsigned right, unsigned y, const char *line)
{
  const unsigned width = u8g2_GetStrWidth(&graphics, line);
  text(right > width ? right - width : 0, y, line);
}

void page_header(const char *heading, Tone tone)
{
  accent(0, 0, LCD_WIDTH, header_line + 1, tone);
  HAL::setFont(u8g2_font_9x15B_mr);
  text(margin, 17, heading);
  HAL::setFont(u8g2_font_8x13_mr);
  char meter[13];
  std::snprintf(meter, sizeof(meter), "%u FPS", current_fps);
  right_text(LCD_WIDTH - margin, 17, meter);
  u8g2_DrawHLine(&graphics, margin, header_line, LCD_WIDTH - 2U * margin);
}

void page_footer(const char *left, const char *right)
{
  accent(0, footer_line, LCD_WIDTH, LCD_HEIGHT - footer_line, slate);
  u8g2_DrawHLine(&graphics, margin, footer_line, LCD_WIDTH - 2U * margin);
  text(margin, 130, left);
  right_text(LCD_WIDTH - margin, 130, right);
}

void status_row(unsigned y, const char *label, const char *value, Tone tone = neutral)
{
  text(margin, y, label);
  accent(104, static_cast<int>(y) - 11, LCD_WIDTH - 104, 12, tone);
  right_text(LCD_WIDTH - margin, y, value);
}

unsigned baud_index(uint32_t rate)
{
  for (unsigned i = 0; i < UART_BAUD_COUNT; ++i)
    if (uart_bauds[i] == rate) return i;
  return 0;
}

void select_row(float y)
{
  const int top = static_cast<int>(y) - 11;
  accent(0, top, LCD_WIDTH, 15, mint);
  HAL::setDrawType(2);
  HAL::drawRBox(4, top, LCD_WIDTH - 8, 15, 2);
  HAL::setDrawType(1);
}

/* —— 自绘页的平滑选择框 ——
 * 帧频依赖的固定比例缓动在实际刷新率下太快或太慢，这里改成时间基指数逼近：
 * 每经过 time_constant_ms，剩余距离约衰减到 1/e。 */
float menu_sel_y;                 // 选择框当前纵坐标（带小数，逐帧逼近）
const void *menu_sel_owner;       // 当前选择框所属页面标识
bool menu_sel_owner_set;          // 是否已记录页面标识
bool menu_sel_moving;             // 本帧选择框仍在移动，需要继续刷新
uint32_t menu_sel_at;             // 上次缓动时刻
constexpr uint32_t menu_sel_time_constant_ms = 70; // 约 0.3s 收敛到 1 像素内

/* 列表类页面绘制时调用：owner 相同则缓动，换页则直接落位，避免选择框跨页飞行 */
float animate_selector(unsigned target_y, const void *owner)
{
  const uint32_t now = HAL_GetTick();
  const float target = static_cast<float>(target_y);
  if (!menu_sel_owner_set || owner != menu_sel_owner)
  {
    menu_sel_y = target;
    menu_sel_owner = owner;
    menu_sel_owner_set = true;
    menu_sel_at = now;
    return menu_sel_y;
  }
  const float distance = target - menu_sel_y;
  if (std::fabs(distance) < 0.5f)
  {
    // 静止期间同步时钟，避免下次移动时累计出一个过大的 dt 而瞬间跳行
    menu_sel_y = target;
    menu_sel_at = now;
    return menu_sel_y;
  }
  // 指数衰减：dt 越大推进越多，与刷新率解耦
  const float dt = static_cast<float>(now - menu_sel_at);
  menu_sel_at = now;
  menu_sel_y += distance * (1.0f - std::exp(-dt / static_cast<float>(menu_sel_time_constant_ms)));
  if (std::fabs(target - menu_sel_y) < 0.5f) menu_sel_y = target;
  menu_sel_moving = true;
  return menu_sel_y;
}

void draw_lab_menu(const ui_lab::PageInfo &page)
{
  for (unsigned i = 0; i < page.count; ++i)
  {
    const unsigned y = 41 + i * 16U;
    text(margin, y, page.entries[i].label);
    right_text(LCD_WIDTH - margin, y, ">");
  }
  select_row(animate_selector(41 + lab.cursor() * 16U, ui_lab::id(lab.page)));
  page_footer("Dial: Open", "USER: Back");
}

void draw_lab_color(Tone color)
{
  accent(0, transition_top, LCD_WIDTH, footer_line - transition_top, color);
  HAL::drawBox(0, transition_top, LCD_WIDTH, footer_line - transition_top);
}

void draw_gray_steps()
{
  constexpr int columns = LCD_WIDTH / gray_steps;
  for (unsigned i = 0; i < gray_steps; ++i)
  {
    const int x = i * columns;
    accent(x, 48, columns, 44, static_cast<Tone>(gray_base + i));
    HAL::drawBox(x, 48, columns, 44);
  }
  text(margin, 107, "BLACK");
  right_text(LCD_WIDTH - margin, 107, "WHITE");
}

void draw_pixel_grid()
{
  HAL::drawFrame(0, transition_top, LCD_WIDTH, footer_line - transition_top);
  for (unsigned x = 16; x < LCD_WIDTH; x += 16)
    HAL::drawVLine(x, transition_top, footer_line - transition_top);
  for (unsigned y = transition_top + 16; y < footer_line; y += 16)
    HAL::drawHLine(0, y, LCD_WIDTH);
}

void draw_input_test()
{
  char value[14];
  std::snprintf(value, sizeof(value), "%lu", (unsigned long)lab.next);
  status_row(49, "Next", value, blue);
  std::snprintf(value, sizeof(value), "%lu", (unsigned long)lab.previous);
  status_row(73, "Previous", value, amber);
  std::snprintf(value, sizeof(value), "%lu", (unsigned long)lab.pressed);
  status_row(97, "Dial presses", value, mint);
}

void draw_lab_toggle()
{
  static bool initial = false;
  static astra::CheckBox widget(initial);
  static const std::vector<float> origin = {0, 0};
  if (lab.enabled) widget.check();
  else widget.uncheck();
  text(margin, 61, "Sample switch");
  accent(200, 48, 28, 20, lab.enabled ? mint : slate);
  widget.renderIndicator(211, 51, origin);
  status_row(89, "Value", lab.enabled ? "ON" : "OFF");
}

void draw_lab_slider()
{
  static unsigned char initial = 50;
  static astra::Slider widget("Level", 0, 100, 5, initial);
  static const std::vector<float> origin = {0, 0};
  widget.value = lab.level;
  widget.init();
  char value[8];
  std::snprintf(value, sizeof(value), "%u%%", (unsigned)lab.level);
  status_row(49, "Sample level", value);
  widget.renderIndicator(19, 64, origin);
  HAL::drawRFrame(42, 63, 174, 15, 3);
  HAL::drawBox(45, 67, 168U * lab.level / 100U, 7);
}

void draw_lab_dialog()
{
  HAL::drawRFrame(25, 30, 190, 77, 5);
  text(42, 49, "Apply test value?");
  text(58, 72, "Cancel");
  text(58, 94, "Confirm");
  const unsigned y = lab.cursor() == 0U ? 72U : 94U;
  HAL::setDrawType(2);
  HAL::drawRBox(42, y - 11, 153, 15, 2);
  HAL::setDrawType(1);
}

/* —— 新增组件：勾选清单 —— */
void draw_checklist()
{
  static const char *const labels[ui_lab::check_count] = {"UART", "ADC", "PWM", "RGB"};
  for (unsigned i = 0; i < ui_lab::check_count; ++i)
  {
    const unsigned y = 41 + i * 16U;
    const bool on = (lab.checks & (1U << i)) != 0U;
    // 两格方框：勾选后仅左半格填充，右半格留空形成对照
    HAL::drawFrame(10, static_cast<int>(y) - 10, 9, 9);
    if (on)
    {
      HAL::setDrawType(2);
      HAL::drawBox(11, static_cast<int>(y) - 9, 7, 7);
      HAL::setDrawType(1);
    }
    text(margin + 10, y, labels[i]);
    right_text(LCD_WIDTH - margin, y, on ? "ON" : "OFF");
  }
  select_row(animate_selector(41 + lab.cursor() * 16U, ui_lab::id(lab.page)));
  page_footer("Dial: Select", "USER: Back");
}

/* —— 新增组件：选项行（数值条 + 刻度） —— */
void draw_options()
{
  const unsigned x0 = 16, bar_w = 208;
  text(margin, 42, "Level");
  char hint[8];
  std::snprintf(hint, sizeof(hint), "%u%%", (unsigned)lab.value);
  right_text(LCD_WIDTH - margin, 42, hint);
  accent(x0 + 2, 54, bar_w * lab.value / 100U, 12, mint);
  HAL::drawRFrame(x0, 53, bar_w, 14, 3);
  for (unsigned i = 0; i <= 10; ++i)
  {
    const unsigned x = x0 + bar_w * i / 10U;
    HAL::drawVLine(x, 70, (i % 5U == 0U) ? 5U : 3U);
  }
  HAL::drawVLine(x0 + bar_w * lab.value / 100U, 50, 3);
  page_footer("Dial: Adjust", "USER: Back");
}

/* —— 新增组件：单选组 —— */
void draw_radio()
{
  static const char *const labels[ui_lab::radio_count] = {"Off", "Low", "High"};
  for (unsigned i = 0; i < ui_lab::radio_count; ++i)
  {
    const unsigned y = 41 + i * 18U;
    const unsigned cy = y - 4U;
    u8g2_DrawCircle(&graphics, 16, cy, 5, U8G2_DRAW_ALL);
    if (lab.radio == i)
    {
      // 实心圆点：用圆角实心块代替 Disc（低频刷新时 Disc 会产生斜纹）
      HAL::drawRBox(13, cy - 3, 7, 7, 3);
    }
    text(28, y, labels[i]);
  }
  select_row(animate_selector(41 + lab.cursor() * 18U, ui_lab::id(lab.page)));
  page_footer("Dial: Select", "USER: Back");
}

/* —— 新增组件：进度条（周期动画 / 暂停） —— */
void draw_progress()
{
  char value[8];
  std::snprintf(value, sizeof(value), "%u%%", (unsigned)lab.value);
  status_row(46, "Progress", value, blue);
  HAL::drawRFrame(16, 58, 208, 14, 3);
  if (lab.value != 0U)
  {
    accent(18, 60, 204U * lab.value / 100U, 10, blue);
    HAL::drawBox(18, 60, 204U * lab.value / 100U, 10);
  }
  status_row(88, "Paused", bar_paused ? "YES" : "NO", bar_paused ? amber : slate);
  page_footer("Dial: Pause", "USER: Back");
}

/* —— 新增组件：步进器 —— */
void draw_stepper()
{
  HAL::drawRFrame(34, 40, 172, 40, 5);
  // 两侧「-」「+」按钮：旋钮连续加减，比三角箭头更直观
  HAL::drawRFrame(36, 52, 18, 17, 2);
  HAL::drawRFrame(186, 52, 18, 17, 2);
  HAL::drawHLine(42, 60, 7);
  HAL::drawHLine(193, 60, 7);
  HAL::drawVLine(196, 56, 9);
  char value[8], count[14];
  std::snprintf(value, sizeof(value), "%u", (unsigned)lab.value);
  std::snprintf(count, sizeof(count), "%u step", (unsigned)(lab.value / 5U));
  const unsigned width = u8g2_GetStrWidth(&graphics, value);
  text(120U - width / 2U, 68, value);
  status_row(100, "Count", count, mint);
  page_footer("Dial: Step", "USER: Back");
}

/* —— 新增组件：条形图 —— */
void draw_bars()
{
  // 相位错开的声波状条形，便于对照屏幕像素连续性
  const float phase = std::fmod(static_cast<float>(HAL_GetTick() - bar_since), static_cast<float>(bar_period_ms))
      / static_cast<float>(bar_period_ms) * 2.0f * 3.14159265f;
  for (unsigned i = 0; i < 12; ++i)
  {
    const float wave = 0.5f + 0.5f * std::sin(phase + static_cast<float>(i) * 0.6f);
    const unsigned height = 6U + static_cast<unsigned>(wave * 46U);
    const unsigned x = margin + i * 17U;
    const unsigned top = footer_line - 6U - height;
    accent(x, top, 11, height, bar_paused ? amber : mint);
    HAL::drawFrame(x, top, 11, height);
    HAL::drawBox(x + 2, top + 2, 7, height - 4);
  }
  char value[20];
  std::snprintf(value, sizeof(value), "%lu ms", (unsigned long)(HAL_GetTick() - bar_since));
  status_row(40, "Elapsed", value);
  status_row(56, "Paused", bar_paused ? "YES" : "NO", bar_paused ? amber : slate);
  page_footer("Dial: Pause", "USER: Back");
}

/* —— 首页入口：Theme：四套配色实时切换 —— */
static const char *const theme_names[theme_count] = {"Ice", "Mint", "Amber", "Rose"};

void draw_theme()
{
  const auto &palette = theme_palettes[theme_index];
  char value[8];
  page_header("THEME", mint);
  text(margin, 42, "Palette");
  right_text(LCD_WIDTH - margin, 42, theme_names[theme_index]);
  // 当前配色的七个入口色块，与首页磁贴顺序一致
  for (unsigned i = 0; i < home_count; ++i)
  {
    const unsigned x = 15 + i * 30U;
    accent(x, 54, 24, 24, palette[i]);
    HAL::drawFrame(x, 54, 24, 24);
    if (i == theme_index)
    {
      // 标出当前配色对应的高亮块
      HAL::setDrawType(2);
      HAL::drawRBox(x + 8, 60, 8, 12, 2);
      HAL::setDrawType(1);
    }
  }
  std::snprintf(value, sizeof(value), "%u/%u", theme_index + 1U, theme_count);
  status_row(94, "Scheme", value);
  page_footer("Dial: Switch", "USER: Back");
}

/* —— 首页入口：Scope：滚动波形 —— */
void scope_poll(uint32_t now)
{
  if (now - scope_at < 40U) return;   // 25 Hz 采样
  scope_at = now;
  const device_state_t &s = *device_state();
  scope[scope_head] = static_cast<uint8_t>(s.adc_valid ? std::min<unsigned>(s.adc_raw >> 4U, 255U) : 0U);
  scope_head = (scope_head + 1U) % scope_points;
}

void draw_scope()
{
  page_header("SCOPE", blue);
  const unsigned top = 30, bottom = 102, left = 14, right = 226;
  HAL::drawFrame(left, top, right - left, bottom - top);
  for (unsigned x = left + 8; x < right; x += 16) HAL::drawVLine(x, top + 1, 4);
  HAL::drawHLine(left + 1, (top + bottom) / 2U, 3);

  // 从最旧的样本画到最新的样本，最新的落在最右侧
  int prev_x = -1, prev_y = -1;
  for (unsigned i = 0; i < scope_points; ++i)
  {
    const int x = static_cast<int>(left + 1 + i * (right - left - 2U) / (scope_points - 1U));
    const int y = static_cast<int>(bottom - 1 - scope[(scope_head + i) % scope_points] * (bottom - top - 2U) / 255U);
    if (prev_x >= 0) u8g2_DrawLine(&graphics, prev_x, prev_y, x, y);
    prev_x = x;
    prev_y = y;
  }

  const device_state_t &s = *device_state();
  char value[24];
  if (s.adc_valid)
    std::snprintf(value, sizeof(value), "%u mV  raw %u", (unsigned)s.adc_mv, (unsigned)s.adc_raw);
  else
    std::snprintf(value, sizeof(value), "Unavailable");
  text(margin, 111, value);
  page_footer("Dial: Read", "USER: Back");
}

/* —— 首页入口：Timer：秒表 —— */
uint32_t timer_value(uint32_t now)
{
  return timer_elapsed + (timer_running ? now - timer_started_at : 0U);
}

void draw_timer()
{
  char line[20];
  const uint32_t t = timer_value(HAL_GetTick());
  page_header("TIMER", amber);
  std::snprintf(line, sizeof(line), "%02lu:%02lu.%03lu",
                (unsigned long)(t / 60000U), (unsigned long)((t / 1000U) % 60U), (unsigned long)(t % 1000U));
  HAL::setFont(u8g2_font_9x15B_mr);
  const unsigned width = u8g2_GetStrWidth(&graphics, line);
  text((LCD_WIDTH - width) / 2U, 68, line);
  HAL::setFont(u8g2_font_8x13_mr);
  status_row(94, "State", timer_running ? "Running" : "Paused", timer_running ? mint : amber);
  page_footer("Dial: Start/Stop", "USER: Back");
}

void draw_adc()
{
  const device_state_t &s = *device_state();
  char value[23];
  page_header("ADC PA2", mint);
  if (s.adc_valid)
  {
    std::snprintf(value, sizeof(value), "%u mV", (unsigned)s.adc_mv);
    status_row(49, "Voltage", value, blue);
    std::snprintf(value, sizeof(value), "%u / 4095", (unsigned)s.adc_raw);
    status_row(69, "Raw", value);
    std::snprintf(value, sizeof(value), "t=%lu.%03lu s", (unsigned long)(s.adc_sample_at / 1000U),
                  (unsigned long)(s.adc_sample_at % 1000U));
    status_row(89, "Last sample", value);
  }
  else
  {
    status_row(49, "Sample", "Unavailable", amber);
  }
  page_footer("Dial: Read", "USER: Back");
}

void draw_pwm()
{
  const auto &s = *device_state();
  char value[10];
  page_header("PWM PC15", mint);
  status_row(41, "Frequency", "1 kHz");
  status_row(66, "Output", s.pwm_ready ? (s.pwm_on ? "ON" : "OFF") : "Unavailable");
  std::snprintf(value, sizeof(value), "%u%%", (unsigned)s.pwm_duty);
  status_row(88, "Duty", value);
  select_row(static_cast<float>(pwm_row == 0U ? 66 : 88));
  page_footer("Dial: Select", "USER: Back");
}

void draw_level(const char *title, const char *label, Tone tone)
{
  page_header(title, tone);
  char line[20];
  std::snprintf(line, sizeof(line), "%u%%", (unsigned)selected_level);
  text(18, 48, label);
  right_text(222, 48, line);
  accent(16, 64, 208, 16, tone);
  HAL::drawRFrame(18, 64, 204, 16, 3);
  HAL::drawBox(22, 68, selected_level * 196U / 100U, 8);
  page_footer("Dial: Save", "USER: Back");
}

void draw_buzzer()
{
  const auto &state = *device_state();
  const auto &tone = device_buzzer_tones[state.buzzer_tone];
  char value[24];
  page_header("BUZZER", amber);
  std::snprintf(value, sizeof(value), "%s %u Hz", tone.name, (unsigned)tone.frequency_hz);
  status_row(49, "Tone", value);
  std::snprintf(value, sizeof(value), "%u%%", (unsigned)state.buzzer_volume);
  status_row(69, "Volume", value, state.buzzer_volume == 0U ? slate : neutral);
  status_row(89, "Play", state.buzzer_ready ? "Test sound" : "Unavailable");
  select_row(static_cast<float>(49 + buzzer_row * 20U));
  page_footer("Dial: Select", "USER: Back");
}

void draw_buzzer_tone()
{
  const auto &tone = device_buzzer_tones[selected_tone];
  char value[24];
  page_header("BUZZER TONE", amber);
  status_row(49, "Preset", tone.name);
  std::snprintf(value, sizeof(value), "%u Hz", (unsigned)tone.frequency_hz);
  status_row(73, "Frequency", value);
  select_row(static_cast<float>(49));
  page_footer("Dial: Save", "USER: Back");
}

void draw_rgb()
{
  const auto &state = *device_state();
  char value[12];
  page_header("RGB LED", mint);
  status_row(53, "Color", state.rgb_ready ? device_rgb_name(state.rgb_index) : "Unavailable");
  std::snprintf(value, sizeof(value), "%u%%", (unsigned)state.rgb_brightness);
  status_row(77, "Brightness", value);
  select_row(static_cast<float>(53 + rgb_row * 24U));
  page_footer("Dial: Select", "USER: Back");
}

void uart_pins()
{
  char pin[12];
  std::snprintf(pin, sizeof(pin), "TX %s", uart_ports[uart_port].tx_pin);
  text(margin, 41, pin);
  std::snprintf(pin, sizeof(pin), "RX %s", uart_ports[uart_port].rx_pin);
  right_text(LCD_WIDTH - margin, 41, pin);
}

void draw_uart_setup()
{
  const auto u = uart_debug_status(uart_port);
  char value[16];
  page_header(uart_ports[uart_port].name, blue);
  uart_pins();
  status_row(57, "Enabled", u.enabled ? "ON" : "OFF");
  std::snprintf(value, sizeof(value), "%lu", (unsigned long)u.baud);
  status_row(73, "Baud", value);
  status_row(89, "Format", uart_formats[u.format]);
  status_row(105, "Traffic", u.sending ? "Sending" : "View");
  select_row(static_cast<float>(57 + uart_row * 16));
  page_footer(uart_busy ? "UART busy" : "Dial: Select", "USER: Back");
}

void draw_uart_setting()
{
  const auto u = uart_debug_status(uart_port);
  char current[16], next[16];
  const bool baud = detail == Detail::uart_baud;
  page_header(baud ? "BAUD RATE" : "FRAME FORMAT", blue);
  if (baud)
  {
    std::snprintf(current, sizeof(current), "%lu", (unsigned long)u.baud);
    std::snprintf(next, sizeof(next), "%lu", (unsigned long)uart_bauds[uart_choice]);
  }
  else
  {
    std::snprintf(current, sizeof(current), "%s", uart_formats[u.format]);
    std::snprintf(next, sizeof(next), "%s", uart_formats[uart_choice]);
  }
  status_row(52, "Current", current);
  status_row(78, "Turn to set", next);
  select_row(static_cast<float>(78));
  page_footer(uart_busy ? "UART busy" : "Dial: Save", "USER: Back");
}

void draw_uart_traffic()
{
  const auto u = uart_debug_status(uart_port);
  char value[17], label[19];
  const bool monitor = uart_ports[uart_port].monitor;
  std::snprintf(label, sizeof(label), "%s %s", uart_ports[uart_port].name, monitor ? "DBG" : "I/O");
  page_header(label, blue);
  uart_pins();
  if (monitor)
  {
    std::snprintf(value, sizeof(value), "%lu %s", (unsigned long)u.baud, uart_formats[u.format]);
    status_row(57, "Read only", value);
  }
  else
  {
    std::snprintf(value, sizeof(value), "%lu", (unsigned long)u.rx_errors);
    status_row(57, "RX errors", value, u.rx_errors ? rose : neutral);
  }
  std::snprintf(value, sizeof(value), "%lu", (unsigned long)u.rx_bytes);
  status_row(73, "RX bytes", value);
  std::snprintf(value, sizeof(value), "%lu", (unsigned long)u.tx_bytes);
  status_row(89, "TX bytes", value);
  if (u.has_rx) std::snprintf(value, sizeof(value), "0x%02X", (unsigned)u.last_rx);
  status_row(105, "Last RX", u.has_rx ? value : "--");
  page_footer(monitor ? "" : (uart_busy ? "UART busy/off" : (u.sending ? "Sending" : "Dial: Send")),
              "USER: Back");
}

/* —— 首页：完全自绘 ——
 * Astra 的磁贴渲染会把负坐标传给 u8g2（无符号），滑出屏幕的图标会回绕成花屏；
 * 这里直接自己排版和绘制：一屏 4 个、超出后整排滑动，选框也从列表行尺寸形变回磁贴大小。 */
unsigned home_scroll;                    // 当前一屏左端对应的入口下标

/* 首页选框（四个角框），从列表行尺寸形变到磁贴尺寸 */
float hsel_x, hsel_y, hsel_w, hsel_h;
uint32_t hsel_at;
bool hsel_init;

unsigned home_tile_target(unsigned index)
{
  return home_margin_x + (index - home_scroll) * home_slot_step;
}

/* 选中项超出第 4 个槽位时整排向左滚 */
void home_slide(uint32_t now)
{
  const unsigned selected = home->selectIndex;
  home_scroll = selected >= home_slots - 1U ? selected - (home_slots - 1U) : 0U;
  (void)now;

  const auto &config = astra::getUIConfig();
  const float tx = static_cast<float>(home_tile_target(selected) < config.tileSelectBoxMargin
                                          ? 0.0f : home_tile_target(selected) - config.tileSelectBoxMargin);
  const float ty = static_cast<float>(home_icon_top) - config.tileSelectBoxMargin;
  const float tw = config.tileSelectBoxWidth;
  const float th = config.tileSelectBoxHeight;

  if (!hsel_init)
  {
    hsel_x = tx; hsel_y = ty; hsel_w = tw; hsel_h = th;
    hsel_init = true;
    hsel_at = now;
    return;
  }
  const bool moving = std::fabs(tx - hsel_x) >= 0.5f || std::fabs(ty - hsel_y) >= 0.5f
      || std::fabs(tw - hsel_w) >= 0.5f || std::fabs(th - hsel_h) >= 0.5f;
  if (!moving)
  {
    hsel_x = tx; hsel_y = ty; hsel_w = tw; hsel_h = th;
    hsel_at = now;
    return;
  }
  const float k = 1.0f - std::exp(-static_cast<float>(now - hsel_at) / 70.0f);
  hsel_at = now;
  hsel_x += (tx - hsel_x) * k;
  hsel_y += (ty - hsel_y) * k;
  hsel_w += (tw - hsel_w) * k;
  hsel_h += (th - hsel_h) * k;
  input_pending = true;
}

/* 从 System/Tests 等自绘页退回时，让选框先变回列表行尺寸再长大，
 * 与 UART/Periph 退出时 Astra 选框的回弹观感一致 */
void home_selector_morph_from_row()
{
  const auto &config = astra::getUIConfig();
  const float row_x = static_cast<float>(margin) - static_cast<float>(config.selectorMargin);
  hsel_x = std::max(0.0f, row_x);
  hsel_y = static_cast<float>(controls_top);
  hsel_w = 56.0f;
  hsel_h = static_cast<float>(config.listLineHeight);
  hsel_init = true;
  hsel_at = HAL_GetTick();
  input_pending = true;
}

/* 画 Astra 风格的角框（四条短线 + 左上角像素） */
void home_selector_box(Tone tone)
{
  const int x = static_cast<int>(hsel_x), y = static_cast<int>(hsel_y);
  const int w = static_cast<int>(hsel_w), h = static_cast<int>(hsel_h);
  accent(x - 1, y - 1, w + 2, h + 2, tone);
  HAL::setDrawType(2);
  HAL::drawPixel(x, y);
  HAL::drawHLine(x, y, 6);      HAL::drawVLine(x, y, 6);
  HAL::drawHLine(x, y + h - 1, 6); HAL::drawVLine(x, y + h - 6, 6);
  HAL::drawHLine(x + w - 6, y, 6); HAL::drawVLine(x + w - 1, y, 6);
  HAL::drawHLine(x + w - 6, y + h - 1, 6); HAL::drawVLine(x + w - 1, y + h - 6, 6);
  HAL::setDrawType(1);
}

void draw_home()
{
  const auto &palette = theme_palettes[theme_index];
  const unsigned selected = home->selectIndex;
  const unsigned icon = astra::getUIConfig().tilePicWidth;
  page_header("STM32C5", palette[selected]);

  for (unsigned i = 0; i < home->getItemNum(); ++i)
  {
    const int x = static_cast<int>(home_tile_target(i));
    if (x + static_cast<int>(icon) <= 0 || x >= static_cast<int>(LCD_WIDTH)) continue;  // 屏幕外直接跳过
    HAL::drawBMP(static_cast<float>(x), home_icon_top, icon, icon, home->childMenu[i]->pic.data());
  }
  home_selector_box(palette[selected]);

  // 选中项名称固定在屏幕下方居中
  const auto &label = home->childMenu[selected]->title;
  const int width = u8g2_GetStrWidth(&graphics, label.c_str());
  const int label_x = (static_cast<int>(LCD_WIDTH) - width) / 2;
  accent(label_x - 2, home_name_line - 10, width + 4, 14, palette[selected]);
  text(label_x, home_name_line, label.c_str());

  // 两侧箭头提示还有滑出屏幕的入口
  const unsigned y = home_icon_top + 10U;
  if (home_scroll > 0U)
  {
    HAL::drawHLine(2, y + 9, 10); HAL::drawHLine(3, y + 8, 7);
    HAL::drawHLine(4, y + 7, 4);  HAL::drawHLine(5, y + 6, 1);
  }
  if (selected + 1U < home->getItemNum())
  {
    HAL::drawHLine(LCD_WIDTH - 12, y + 9, 10); HAL::drawHLine(LCD_WIDTH - 11, y + 8, 7);
    HAL::drawHLine(LCD_WIDTH - 10, y + 7, 4);  HAL::drawHLine(LCD_WIDTH - 9, y + 6, 1);
  }

  page_footer("Turn: Select", "Dial: Open");
}

void draw_system()
{
  char value[23];
  page_header("SYSTEM", amber);
  std::snprintf(value, sizeof(value), "%lu MHz", (unsigned long)(SystemCoreClock / 1000000U));
  status_row(41, "CPU", value);
  std::snprintf(value, sizeof(value), "%lu s", (unsigned long)(HAL_GetTick() / 1000U));
  status_row(57, "Uptime", value);
  const auto errors = console_rx_errors();
  std::snprintf(value, sizeof(value), "%lu", (unsigned long)errors);
  status_row(73, "UART errors", value, errors == 0U ? neutral : rose);
  status_row(89, "Flash", "Pending swap", amber);
  status_row(105, "Logs", "UART terminal");
  page_footer("", "USER: Back");
}

/* Test Lab 页面绘制入口：常规绘制与滑动期间的旧帧重绘共用 */
void draw_test_lab()
{
  using ui_lab::Page;
  const auto &page = ui_lab::info(lab.page);
  page_header(page.title, mint);
  if (page.count != 0U)
  {
    draw_lab_menu(page);
    return;
  }

  const char *hint = "";
  switch (lab.page)
  {
    case Page::red: draw_lab_color(test_red); break;
    case Page::green: draw_lab_color(test_green); break;
    case Page::blue: draw_lab_color(test_blue); break;
    case Page::white: draw_lab_color(test_white); break;
    case Page::black: draw_lab_color(gray_base); break;
    case Page::gray: draw_gray_steps(); break;
    case Page::grid: draw_pixel_grid(); break;
    case Page::input: draw_input_test(); hint = "Turn or press"; break;
    case Page::toggle: draw_lab_toggle(); hint = "Dial: Toggle"; break;
    case Page::slider: draw_lab_slider(); hint = "Dial: Reset"; break;
    case Page::dialog: draw_lab_dialog(); hint = "Dial: Apply"; break;
    case Page::checklist: draw_checklist(); return;   // 自带页脚
    case Page::options: draw_options(); return;
    case Page::radio: draw_radio(); return;
    case Page::progress: draw_progress(); return;
    case Page::stepper: draw_stepper(); return;
    case Page::bars: draw_bars(); return;
    case Page::result:
      status_row(64, "Selection", lab.confirmed ? "Confirmed" : "Canceled", lab.confirmed ? mint : amber);
      break;
    default: break;
  }
  page_footer(hint, "USER: Back");
}

void decorate_controls()
{
  page_header("PERIPHERALS", mint);
  const int y = static_cast<int>(launcher.getSelector()->y + launcher.getCamera()->y);
  const int top = std::max<int>(controls_top, y);
  const int end = std::min<int>(footer_line, y + astra::getUIConfig().listLineHeight);
  accent(0, top, 176, end - top, mint);
  page_footer("Dial: Select", "USER: Back");
}

void decorate_uart_menu()
{
  page_header("UART PORTS", blue);
  const auto &config = astra::getUIConfig();
  for (unsigned i = 0; i < UART_PORT_COUNT; ++i)
  {
    const int y = static_cast<int>(uart_menu->getItemPosition(i).y + launcher.getCamera()->y
                                    + config.listTextHeight + config.listTextMargin);
    if (y < static_cast<int>(controls_top) + 10 || y >= static_cast<int>(footer_line)) continue;
    const bool enabled = uart_debug_status(i).enabled;
    const char *label = uart_ports[i].monitor ? "MON" : (enabled ? "ON" : "OFF");
    accent(192, y - 10, 40, 12, uart_ports[i].monitor ? blue : (enabled ? mint : slate));
    right_text(LCD_WIDTH - 16, y, label);
  }
  page_footer("Dial: Open", "USER: Back");
}

std::vector<unsigned char> icon(HomeItem item)
{
  constexpr unsigned width = 40, height = 40;
  std::vector<unsigned char> bitmap(width * height / 8U);
  auto rect = [&bitmap, width](unsigned x0, unsigned y0, unsigned w, unsigned h)
  {
    for (unsigned y = y0; y < y0 + h; ++y)
      for (unsigned x = x0; x < x0 + w; ++x)
        bitmap[y * (width / 8U) + x / 8U] |= 1U << (x % 8U);
  };
  if (item == home_uart)
  {
    rect(5, 12, 28, 3); rect(7, 26, 28, 3);
    for (unsigned i = 0; i < 6; ++i)
    {
      rect(28 + i, 7 + i, 3, 2); rect(28 + i, 19 - i, 3, 2);
      rect(10 - i, 21 + i, 3, 2); rect(10 - i, 33 - i, 3, 2);
    }
  }
  else if (item == home_periph)
  {
    for (unsigned y : {9U, 19U, 29U}) rect(6, y, 28, 2);
    rect(11, 6, 4, 8); rect(24, 16, 4, 8); rect(16, 26, 4, 8);
  }
  else if (item == home_system)
  {
    rect(6, 6, 28, 2); rect(6, 30, 28, 2); rect(6, 6, 2, 26); rect(32, 6, 2, 26);
    rect(12, 21, 4, 6); rect(18, 15, 4, 12); rect(24, 11, 4, 16); rect(14, 35, 12, 2);
  }
  else if (item == home_tests)
  {
    // Tests：三根柱子 + 右下勾，坐标都落在网格上，避免斜线对不齐的错位感
    rect(4, 32, 30, 2);                                        // 基线
    rect(6, 22, 5, 10);                                        // 柱 1
    rect(14, 15, 5, 17);                                       // 柱 2
    rect(22, 8, 5, 24);                                        // 柱 3
    rect(29, 22, 2, 2); rect(31, 20, 2, 2); rect(33, 18, 4, 2); // 勾
  }
  else if (item == home_theme)
  {
    // Theme：外框 + 实心色块 + 空心色块，代表可切换的配色
    rect(5, 5, 30, 2); rect(5, 5, 2, 30); rect(33, 5, 2, 30); rect(5, 33, 30, 2);
    rect(10, 10, 8, 8);
    rect(22, 22, 8, 2); rect(22, 22, 2, 8); rect(28, 22, 2, 8); rect(22, 28, 8, 2);
  }
  else if (item == home_scope)
  {
    // Scope：方框内一段方波
    rect(4, 6, 32, 2); rect(4, 32, 32, 2); rect(4, 6, 2, 28); rect(34, 6, 2, 28);
    rect(8, 24, 6, 2); rect(12, 14, 2, 12); rect(12, 14, 10, 2);
    rect(20, 14, 2, 12); rect(20, 24, 8, 2);
  }
  else
  {
    // Timer：圆形表盘 + 表冠 + 两根指针
    rect(17, 2, 8, 4);                                   // 表冠
    // 24×24 圆角框 = 圆表盘，圆角半径取一半
    for (unsigned i = 0; i < 40; ++i)
    {
      const float a = static_cast<float>(i) * 9.0f * 3.14159265f / 180.0f;
      rect(20 + static_cast<unsigned>(std::lround(std::cos(a) * 15.0f)),
           22 + static_cast<unsigned>(std::lround(std::sin(a) * 15.0f)), 2, 2);
    }
    rect(19, 13, 3, 10);                                 // 时针
    rect(21, 21, 9, 3);                                  // 分针
  }
  return bitmap;
}

} // namespace

extern "C" void ui_init(void)
{
  (void)HAL::inject(&platform);
  auto &config = astra::getUIConfig();
  config.tileAnimationSpeed = 91;
  config.tileFixedLayout = true;   // 坐标由 home_slide() 指定，不启用 Astra 的摄像机
  config.listAnimationSpeed = 91;
  config.selectorXAnimationSpeed = 91;
  config.selectorYAnimationSpeed = 91;
  config.selectorWidthAnimationSpeed = 91;
  config.selectorHeightAnimationSpeed = 91;
  config.cameraAnimationSpeed = 91;
  config.menuLoop = false;
  config.listLineHeight = 20;
  config.listTextHeight = 11;
  config.listTopMargin = controls_top;
  config.tilePicWidth = 40;
  config.tilePicHeight = 40;
  config.tilePicMargin = home_slot_step - config.tilePicWidth;
  config.tilePicTopMargin = home_icon_top;
  config.tileSelectBoxWidth = config.tilePicWidth + 2 * config.tileSelectBoxMargin;
  config.tileSelectBoxHeight = config.tilePicHeight + 2 * config.tileSelectBoxMargin;
  config.fadeAnimationSpeed = 0;

  static astra::Tile menu("Device");
  static astra::List ports("UART", icon(home_uart));
  static astra::List outputs("Periph", icon(home_periph));
  static astra::List system("System", icon(home_system));
  static astra::List tests("Tests", icon(home_tests));
  static astra::List theme("Theme", icon(home_theme));
  static astra::List scope("Scope", icon(home_scope));
  static astra::List timer("Timer", icon(home_timer));
  static astra::List adc("ADC"), pwm("PWM"), buzzer("Buzzer"), rgb("RGB LED");
  static astra::List u1("USART1"), u2("USART2"), u4("UART4"), u5("UART5");
  home = &menu;
  controls = &outputs;
  uart_menu = &ports;

  menu.addItem(&ports);
  menu.addItem(&outputs);
  menu.addItem(&system);
  menu.addItem(&tests);
  menu.addItem(&theme);
  menu.addItem(&scope);
  menu.addItem(&timer);
  ports.addItem(&u1);
  ports.addItem(&u2);
  ports.addItem(&u4);
  ports.addItem(&u5);
  outputs.addItem(&adc);
  outputs.addItem(&pwm);
  outputs.addItem(&buzzer);
  outputs.addItem(&rgb);
  outputs.refreshBoundary(0, 3);
  ports.refreshBoundary(0, 3);
  launcher.init(home);
  fps_since = HAL_GetTick();
  started = true;
}

static void rotate(unsigned &item, unsigned count, ui_event_t event)
{
  if (event == UI_NEXT && item + 1U < count) ++item;
  if (event == UI_PREVIOUS && item > 0U) --item;
}

static void handle_detail(ui_event_t event)
{
  const bool enter = event == UI_ENTER;
  const bool back = event == UI_BACK;
  if (detail == Detail::uart_setup)
  {
    if (back) { detail = Detail::none; return; }
    rotate(uart_row, 4, event);
    if (!enter) return;
    const auto u = uart_debug_status(uart_port);
    uart_busy = false;
    switch (uart_row)
    {
      case 0: uart_busy = !uart_debug_enable(uart_port, !u.enabled); break;
      case 1: uart_choice = baud_index(u.baud); detail = Detail::uart_baud; break;
      case 2: uart_choice = u.format; detail = Detail::uart_format; break;
      case 3: detail = Detail::uart_traffic; break;
    }
  }
  else if (detail == Detail::uart_baud || detail == Detail::uart_format)
  {
    if (back) { uart_busy = false; detail = Detail::uart_setup; return; }
    const bool baud = detail == Detail::uart_baud;
    rotate(uart_choice, baud ? UART_BAUD_COUNT : UART_FORMAT_COUNT, event);
    if (enter)
    {
      const auto u = uart_debug_status(uart_port);
      uart_busy = !uart_debug_set_format(uart_port, baud ? uart_choice : baud_index(u.baud),
                                       baud ? u.format : uart_choice);
      if (!uart_busy) detail = Detail::uart_setup;
    }
  }
  else if (detail == Detail::uart_traffic)
  {
    if (back)
    {
      uart_busy = false;
      detail = uart_ports[uart_port].monitor ? Detail::none : Detail::uart_setup;
    }
    else if (enter && !uart_ports[uart_port].monitor)
    {
      uart_busy = !uart_debug_test_tx(uart_port);
    }
  }
  else if (detail == Detail::duty || detail == Detail::buzzer_volume || detail == Detail::rgb_brightness)
  {
    if (event == UI_NEXT) selected_level = std::min<unsigned>(100, selected_level + 5U);
    if (event == UI_PREVIOUS) selected_level = selected_level >= 5U ? selected_level - 5U : 0U;
    if (enter || back)
    {
      switch (detail)
      {
        case Detail::buzzer_volume:
          if (enter) (void)device_set_buzzer_volume(selected_level);
          detail = Detail::buzzer;
          break;
        case Detail::rgb_brightness:
          if (enter) (void)device_set_rgb_brightness(selected_level);
          detail = Detail::rgb;
          break;
        default:
          if (enter) (void)device_set_pwm_duty(selected_level);
          detail = Detail::pwm;
          break;
      }
    }
  }
  else if (detail == Detail::buzzer)
  {
    if (back) { detail = Detail::none; return; }
    rotate(buzzer_row, 3, event);
    if (!enter) return;
    if (buzzer_row == 0U)
    {
      selected_tone = device_state()->buzzer_tone;
      detail = Detail::buzzer_tone;
    }
    else if (buzzer_row == 1U)
    {
      selected_level = device_state()->buzzer_volume;
      detail = Detail::buzzer_volume;
    }
    else (void)device_execute(DEVICE_BEEP);
  }
  else if (detail == Detail::buzzer_tone)
  {
    rotate(selected_tone, DEVICE_BUZZER_TONE_COUNT, event);
    if (enter) (void)device_set_buzzer_tone(selected_tone);
    if (enter || back) detail = Detail::buzzer;
  }
  else if (detail == Detail::rgb)
  {
    if (back) { detail = Detail::none; return; }
    rotate(rgb_row, 2, event);
    if (!enter) return;
    if (rgb_row == 0U) (void)device_execute(DEVICE_RGB_NEXT);
    else
    {
      selected_level = device_state()->rgb_brightness;
      detail = Detail::rgb_brightness;
    }
  }
  else if (detail == Detail::pwm)
  {
    if (back) { detail = Detail::none; return; }
    rotate(pwm_row, 2, event);
    if (!enter) return;
    if (pwm_row == 0U) (void)device_execute(DEVICE_PWM_TOGGLE);
    else { selected_level = device_state()->pwm_duty; detail = Detail::duty; }
  }
  else
  {
    if (detail == Detail::tests)
    {
      // 动画类页面：旋转与短按合并为「暂停 / 继续」，返回键仍交给 Test Lab 处理
      if (ui_lab::animated(lab.page))
      {
        if (event == UI_ENTER || event == UI_PREVIOUS || event == UI_NEXT)
        {
          toggle_pause(HAL_GetTick());
          return;
        }
      }
      if (!lab.input(event)) detail = Detail::none;
    }
    else if (detail == Detail::system)
    {
      // 状态页：短按或返回退出
      if (back || enter) detail = Detail::none;
    }
    else if (detail == Detail::theme)
    {
      // 旋转循环切换配色，短按或返回退出
      if (event == UI_NEXT || event == UI_PREVIOUS)
        theme_index = static_cast<uint8_t>((theme_index + (event == UI_NEXT ? 1U : theme_count - 1U)) % theme_count);
      if (back || enter) detail = Detail::none;
    }
    else if (detail == Detail::scope)
    {
      if (back) detail = Detail::none;
      else if (enter) (void)device_execute(DEVICE_ADC_READ);   // 短按立即补采一次
    }
    else if (detail == Detail::timer)
    {
      // 短按开始/暂停，返回键退出
      if (enter)
      {
        const uint32_t now = HAL_GetTick();
        if (timer_running)
        {
          timer_elapsed = timer_value(now);
          timer_running = false;
        }
        else
        {
          timer_started_at = now - timer_elapsed;   // 从暂停处继续
          timer_running = true;
        }
      }
      else if (back)
      {
        detail = Detail::none;
      }
    }
    else if (back)
    {
      detail = Detail::none;
    }
    else if (enter && detail == Detail::adc)
    {
      (void)device_execute(DEVICE_ADC_READ);
    }
  }
}

static void route_input(ui_event_t event)
{
  if (detail != Detail::none)
  {
    input_pending = true;
    handle_detail(event);
    return;
  }

  auto *menu = launcher.getCurrentMenu();
  if (event == UI_PREVIOUS || event == UI_NEXT)
  {
    const int target = static_cast<int>(menu->selectIndex) + (event == UI_NEXT ? 1 : -1);
    if (target >= 0 && target < menu->getItemNum())
    {
      launcher.getSelector()->go(static_cast<unsigned char>(target));
      input_pending = true;
    }
    return;
  }
  input_pending = true;
  if (event == UI_BACK && menu != home) (void)launcher.close();
  if (event != UI_ENTER) return;

  if (menu == home)
  {
    switch (menu->selectIndex)
    {
      case home_uart:
      case home_periph: (void)launcher.open(); break;
      case home_system: detail = Detail::system; break;
      case home_tests: lab.page = ui_lab::Page::root; detail = Detail::tests; break;
      case home_theme: detail = Detail::theme; break;
      case home_scope:
        // 进入时清空波形，从右侧重新滚动
        std::memset(scope, 0, sizeof(scope));
        scope_head = 0;
        scope_at = 0;
        detail = Detail::scope;
        break;
      case home_timer: detail = Detail::timer; break;
    }
  }
  else if (menu == uart_menu)
  {
    uart_port = menu->selectIndex;
    uart_row = 0;
    uart_busy = false;
    detail = uart_ports[uart_port].monitor ? Detail::uart_traffic : Detail::uart_setup;
  }
  else if (menu == controls)
  {
    switch (menu->selectIndex)
    {
      case 0: detail = Detail::adc; break;
      case 1: pwm_row = 0; detail = Detail::pwm; break;
      case 2: buzzer_row = 0; detail = Detail::buzzer; break;
      case 3: rgb_row = 0; detail = Detail::rgb; break;
    }
  }
}

static unsigned page_depth()
{
  switch (detail)
  {
    case Detail::none: return launcher.getCurrentMenu() == home ? 0U : 1U;
    case Detail::system:
    case Detail::theme:
    case Detail::scope:
    case Detail::timer: return 1U;
    case Detail::tests: return ui_lab::info(lab.page).depth;
    case Detail::adc:
    case Detail::pwm:
    case Detail::buzzer:
    case Detail::rgb:
    case Detail::uart_setup: return 2U;
    case Detail::uart_traffic: return uart_ports[uart_port].monitor ? 2U : 3U;
    default: return 3U;
  }
}

extern "C" void ui_input(ui_event_t event)
{
  if (!started)
  {
    return;
  }
  const auto *menu_before = launcher.getCurrentMenu();
  const auto detail_before = detail;
  const auto lab_before = lab.page;
  const unsigned depth_before = page_depth();
  route_input(event);
  const bool self_drawn_before = detail_before == Detail::system || detail_before == Detail::theme
      || detail_before == Detail::scope || detail_before == Detail::timer
      || (detail_before == Detail::tests && lab_before == ui_lab::Page::root);
  const bool back_to_home = detail == Detail::none && launcher.getCurrentMenu() == home;
  if (detail_before != detail || menu_before != launcher.getCurrentMenu()
      || (detail == Detail::tests && lab_before != lab.page))
  {
    begin_slide(HAL_GetTick(), page_depth() > depth_before ? Slide::enter : Slide::back);
    // 退出自绘页回首页时，选框从列表行尺寸形变回磁贴尺寸（与 UART/Periph 一致）
    if (self_drawn_before && back_to_home) home_selector_morph_from_row();
  }
  /* 每次进入动画页都重置时间基准 */
  if (detail == Detail::tests && ui_lab::animated(lab.page)
      && (detail_before != Detail::tests || lab_before != lab.page))
    bar_tick_init = false;
}

extern "C" void ui_poll(uint32_t now, bool display_available)
{
  const uint32_t meter_elapsed = now - fps_since;
  if (meter_elapsed >= 1000U)
  {
    current_fps = (updated_frames * 1000U + meter_elapsed / 2U) / meter_elapsed;
    updated_frames = 0;
    fps_since = now;
  }
  if (!started || !display_available)
  {
    displayed_valid = false;
    flushing = false;
    slide = Slide::none;
    return;
  }
  const uint32_t elapsed = now - last_render;
  /* 进入动画页时把时间基准对齐当前时刻，避免用 0 起算而一次性追赶 */
  if (detail == Detail::tests && ui_lab::animated(lab.page) && !bar_tick_init)
  {
    progress_at = now;
    bar_since = now;
    bar_elapsed = 0;
    bar_paused = false;
    bar_tick_init = true;
  }
  /* 周期动画页：按时间自动推进进度；平滑选择框仍在移动时也要续帧 */
  if (detail == Detail::tests && ui_lab::animated(lab.page))
  {
    if (lab.page == ui_lab::Page::progress && !bar_paused)
    {
      while (now - progress_at >= progress_step_ms)
      {
        progress_at += progress_step_ms;
        lab.value = static_cast<uint8_t>(lab.value >= 100U ? 0U : lab.value + 1U);
      }
    }
    else if (bar_paused)
    {
      progress_at = now;  // 暂停期间不累积欠账，继续时从当前时刻接着走
    }
    if (!bar_paused) input_pending = true;
  }
  if (menu_sel_moving) input_pending = true;
  if (detail == Detail::scope) input_pending = true;                              // 波形持续滚动
  if (detail == Detail::timer && timer_running && now - last_render >= 10U) input_pending = true;
  const bool redraw = input_pending && elapsed >= input_render_min_ms;
  if (flushing && (!redraw || !displayed_valid))
  {
    flush_strip();
    return;
  }
  if (!redraw && elapsed < render_interval_ms) return;
  last_render = now;
  input_pending = false;
  menu_sel_moving = false;  // 本帧绘制会重新判定是否仍需续帧

  HAL::canvasClear();
  std::memset(colors, neutral, sizeof(colors));
  HAL::setDrawType(1);
  switch (detail)
  {
    case Detail::system: draw_system(); break;
    case Detail::theme: draw_theme(); break;
    case Detail::scope: scope_poll(now); draw_scope(); break;
    case Detail::timer: draw_timer(); break;
    case Detail::tests: draw_test_lab(); break;
    case Detail::adc: draw_adc(); break;
    case Detail::pwm: draw_pwm(); break;
    case Detail::uart_setup: draw_uart_setup(); break;
    case Detail::uart_baud:
    case Detail::uart_format: draw_uart_setting(); break;
    case Detail::uart_traffic: draw_uart_traffic(); break;
    case Detail::duty: draw_level("PWM DUTY", "PC15 1 kHz", mint); break;
    case Detail::buzzer: draw_buzzer(); break;
    case Detail::buzzer_tone: draw_buzzer_tone(); break;
    case Detail::buzzer_volume: draw_level("BUZZER VOLUME", "Software level", amber); break;
    case Detail::rgb: draw_rgb(); break;
    case Detail::rgb_brightness: draw_level("RGB BRIGHTNESS", "LED level", mint); break;
    case Detail::none:
      if (launcher.getCurrentMenu() == home)
      {
        home_slide(now);
        draw_home();
      }
      else
      {
        u8g2_SetClipWindow(&graphics, 0, controls_top, LCD_WIDTH, footer_line);
        launcher.update();
        u8g2_SetMaxClipWindow(&graphics);
        if (launcher.getCurrentMenu() == uart_menu) decorate_uart_menu();
        else decorate_controls();
      }
      break;
  }
  compose_slide(HAL_GetTick());
  start_flush();
}
