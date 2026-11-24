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
constexpr unsigned strip_rows = 8;
constexpr unsigned color_cell_rows = 4;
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
constexpr unsigned color_rows = (LCD_HEIGHT + color_cell_rows - 1U) / color_cell_rows;
constexpr uint16_t background = 0x0843;
enum Tone : uint8_t { neutral, blue, mint, amber, rose, slate, test_red, test_green, test_blue, test_white,
                      benchmark_a, benchmark_b, gray_base };
constexpr unsigned gray_steps = 15;

constexpr auto make_palette()
{
  std::array<uint16_t, gray_base + gray_steps> palette{
    0xEFFF, 0x7DDF, 0x6F58, 0xFDF2, 0xFCB7, 0x94D3, 0xF800, 0x07E0, 0x001F, 0xFFFF,
    0x632C, 0x6B6D
  };
  for (unsigned i = 0; i < gray_steps; ++i)
  {
    const unsigned v = 255U * i / (gray_steps - 1U);
    palette[gray_base + i] = ((v >> 3U) << 11U) | ((v >> 2U) << 5U) | (v >> 3U);
  }
  return palette;
}

constexpr auto foreground = make_palette();
enum HomeItem : unsigned { home_uart, home_periph, home_system, home_tests, home_demo1, home_demo2, home_demo3, home_fps, home_fields, home_count };
constexpr std::array<Tone, home_count> page_tone{blue, mint, amber, rose, blue, mint, amber, rose, blue};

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
bool benchmark_interlaced, benchmark_field_odd;
unsigned next_y, next_x;
uint32_t last_render, fps_since;
unsigned updated_frames, current_fps;
bool content_written;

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
  for (unsigned row = top / color_cell_rows; row <= (bottom - 1U) / color_cell_rows; ++row)
  {
    std::memset(colors + row * color_columns + first_column, tone, last_column - first_column + 1U);
  }
}

void start_flush()
{
  next_x = 0;
  next_y = benchmark_interlaced && benchmark_field_odd ? 1U : 0U;
  flushing = true;
  content_written = false;
}

void flush_strip()
{
  if (benchmark_interlaced)
  {
    if (next_y >= LCD_HEIGHT)
    {
      flushing = false;
      benchmark_field_odd = !benchmark_field_odd;
      ++updated_frames;
      return;
    }
    const unsigned tile_offset = (next_y / 8U) * LCD_WIDTH;
    const unsigned color_offset = (next_y / color_cell_rows) * color_columns;
    const unsigned pixel_mask = 1U << (next_y % 8U);
    unsigned offset = 0;
    for (unsigned cell = 0; cell < color_columns; ++cell)
    {
      const uint16_t color = foreground[colors[color_offset + cell]];
      for (unsigned x = cell * color_width; x < (cell + 1U) * color_width; ++x)
      {
        const uint16_t pixel = canvas[tile_offset + x] & pixel_mask ? color : background;
        strip[offset++] = static_cast<uint8_t>(pixel >> 8U);
        strip[offset++] = static_cast<uint8_t>(pixel);
      }
    }
    if (!tft_write_rgb565(0, next_y, LCD_WIDTH, 1, strip))
    {
      flushing = false;
      displayed_valid = false;
      console_report("TFT UI: refresh failed");
      return;
    }
    next_y += 2U;
    return;
  }
  while (next_y < LCD_HEIGHT)
  {
    const unsigned count = std::min<unsigned>(strip_rows, LCD_HEIGHT - next_y);
    const unsigned mask = ((1U << count) - 1U) << (next_y % 8U);
    const unsigned tile_offset = (next_y / 8U) * LCD_WIDTH;
    const auto changed = [&](unsigned cell) {
      const unsigned start = tile_offset + cell * color_width;
      unsigned retint_mask = 0;
      for (unsigned y = next_y; y < next_y + count; y += color_cell_rows)
      {
        const unsigned color_index = (y / color_cell_rows) * color_columns + cell;
        const unsigned bits = std::min<unsigned>(color_cell_rows, next_y + count - y);
        if (colors[color_index] != displayed_colors[color_index])
          retint_mask |= ((1U << bits) - 1U) << (y % 8U);
      }
      for (unsigned x = start; x < start + color_width; ++x)
      {
        if ((((canvas[x] ^ displayed[x]) & mask) | (canvas[x] & retint_mask)) != 0U) return true;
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
      const unsigned color_offset = (y / color_cell_rows) * color_columns;
      const unsigned pixel_mask = 1U << (y % 8U);
      for (unsigned cell = first_cell; cell < end_cell; ++cell)
      {
        const uint16_t color = foreground[colors[color_offset + cell]];
        for (unsigned x = cell * color_width; x < (cell + 1U) * color_width; ++x)
        {
          const uint16_t pixel = canvas[tile_offset + x] & pixel_mask ? color : background;
          strip[offset++] = static_cast<uint8_t>(pixel >> 8U);
          strip[offset++] = static_cast<uint8_t>(pixel);
        }
      }
    }

    if (!tft_write_rgb565(first, next_y, end - first, count, strip))
    {
      flushing = false;
      displayed_valid = false;
      console_report("TFT UI: refresh failed");
      return;
    }

    // Keep the pixel cache in sync with each transmitted strip.
    for (unsigned x = first; x < end; ++x)
    {
      const unsigned index = tile_offset + x;
      displayed[index] = (displayed[index] & ~mask) | (canvas[index] & mask);
    }
    for (unsigned y = next_y; y < next_y + count; y += color_cell_rows)
    {
      const unsigned color_offset = (y / color_cell_rows) * color_columns;
      std::memcpy(displayed_colors + color_offset + first_cell, colors + color_offset + first_cell,
                  end_cell - first_cell);
    }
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

  for (unsigned row = transition_top / color_cell_rows; row < footer_line / color_cell_rows; ++row)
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
  buzzer, buzzer_tone, buzzer_volume, rgb, rgb_brightness, tests, fps_benchmark, fps_fields
};
Detail detail;
ui_lab::State lab;
unsigned uart_port, uart_row, uart_choice, pwm_row;
bool started, uart_busy;
unsigned buzzer_row, rgb_row, selected_tone;
uint8_t selected_level;
bool benchmark_phase;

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

void draw_fps_benchmark()
{
  if (!benchmark_interlaced || !benchmark_field_odd) benchmark_phase = !benchmark_phase;
  accent(0, 0, LCD_WIDTH, LCD_HEIGHT, benchmark_phase ? benchmark_a : benchmark_b);
  HAL::drawBox(0, 0, LCD_WIDTH, LCD_HEIGHT);
  HAL::setDrawType(2);
  HAL::setFont(u8g2_font_9x15B_mr);
  text(margin, 24, benchmark_interlaced ? "INTERLACED" : "FULL SCREEN FPS");
  char value[24];
  std::snprintf(value, sizeof(value), benchmark_interlaced ? "%u FIELDS/s" : "%u FPS", current_fps);
  text(margin, 57, value);
  if (benchmark_interlaced)
  {
    std::snprintf(value, sizeof(value), "%u FRAMES/s", current_fps / 2U);
    text(margin, 82, value);
  }
  HAL::setFont(u8g2_font_8x13_mr);
  text(margin, 126, "USER: Back");
  HAL::setDrawType(1);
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

void select_row(unsigned y, Tone tone = mint)
{
  const int top = static_cast<int>(y) - 11;
  accent(0, top, LCD_WIDTH, 15, tone);
  HAL::setDrawType(2);
  HAL::drawRBox(4, top, LCD_WIDTH - 8, 15, 2);
  HAL::setDrawType(1);
}

float menu_sel_y;
ui_lab::Page menu_sel_page = ui_lab::Page::count;
uint32_t menu_sel_at;
bool menu_sel_moving;

unsigned animated_select_row(unsigned target_y)
{
  const uint32_t now = HAL_GetTick();
  if (menu_sel_page != lab.page)
  {
    menu_sel_page = lab.page;
    menu_sel_y = static_cast<float>(target_y);
    menu_sel_at = now;
    return target_y;
  }
  const float distance = static_cast<float>(target_y) - menu_sel_y;
  const uint32_t elapsed = now - menu_sel_at;
  menu_sel_at = now;
  if (std::fabs(distance) < 0.5f)
  {
    menu_sel_y = static_cast<float>(target_y);
    return target_y;
  }
  menu_sel_y += distance * (1.0f - std::exp(-static_cast<float>(elapsed) / 70.0f));
  if (std::fabs(static_cast<float>(target_y) - menu_sel_y) < 0.5f) menu_sel_y = static_cast<float>(target_y);
  else menu_sel_moving = true;
  return static_cast<unsigned>(menu_sel_y);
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

void draw_lab_menu(const ui_lab::PageInfo &page)
{
  for (unsigned i = 0; i < page.count; ++i)
  {
    const unsigned y = 41 + i * 16U;
    text(margin, y, page.entries[i].label);
    right_text(LCD_WIDTH - margin, y, ">");
  }
  select_row(animated_select_row(41 + lab.cursor() * 16U), rose);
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
  accent(200, 48, 28, 20, lab.enabled ? rose : slate);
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
  accent(42, y - 11, 153, 15, rose);
  HAL::setDrawType(2);
  HAL::drawRBox(42, y - 11, 153, 15, 2);
  HAL::setDrawType(1);
}

void draw_lab_checklist()
{
  static const char *const labels[] = {"UART", "ADC", "PWM", "RGB"};
  for (unsigned i = 0; i < 4U; ++i)
  {
    const unsigned y = 41 + i * 16U;
    HAL::drawFrame(10, y - 10, 9, 9);
    if ((lab.checks & (1U << i)) != 0U) HAL::drawBox(11, y - 9, 7, 7);
    text(30, y, labels[i]);
    right_text(LCD_WIDTH - margin, y, (lab.checks & (1U << i)) != 0U ? "ON" : "OFF");
  }
  select_row(animated_select_row(41 + lab.cursor() * 16U), rose);
}

void draw_lab_options()
{
  constexpr unsigned x = 16, width = 208;
  char value[8];
  std::snprintf(value, sizeof(value), "%u%%", (unsigned)lab.value);
  text(margin, 42, "Level");
  right_text(LCD_WIDTH - margin, 42, value);
  accent(x + 2, 54, width * lab.value / 100U, 12, rose);
  HAL::drawRFrame(x, 53, width, 14, 3);
  for (unsigned i = 0; i <= 10; ++i) HAL::drawVLine(x + width * i / 10U, 70, i % 5U == 0U ? 5U : 3U);
  page_footer("Dial: Adjust", "USER: Back");
}

void draw_lab_radio()
{
  static const char *const labels[] = {"Off", "Low", "High"};
  for (unsigned i = 0; i < 3U; ++i)
  {
    const unsigned y = 41 + i * 18U;
    u8g2_DrawCircle(&graphics, 16, y - 4, 5, U8G2_DRAW_ALL);
    if (lab.radio == i) HAL::drawRBox(13, y - 7, 7, 7, 3);
    text(28, y, labels[i]);
  }
  select_row(animated_select_row(41 + lab.cursor() * 18U), rose);
}

void draw_test_lab()
{
  using ui_lab::Page;
  const auto &page = ui_lab::info(lab.page);
  page_header(page.title, rose);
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
    case Page::result:
      status_row(64, "Selection", lab.confirmed ? "Confirmed" : "Canceled", lab.confirmed ? mint : amber);
      break;
    case Page::checklist: draw_lab_checklist(); hint = "Dial: Toggle"; break;
    case Page::options: draw_lab_options(); hint = "Dial: Adjust"; break;
    case Page::radio: draw_lab_radio(); break;
    default: break;
  }
  page_footer(hint, "USER: Back");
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
  select_row(pwm_row == 0U ? 66 : 88);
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
  page_header("BUZZER", mint);
  std::snprintf(value, sizeof(value), "%s %u Hz", tone.name, (unsigned)tone.frequency_hz);
  status_row(49, "Tone", value);
  std::snprintf(value, sizeof(value), "%u%%", (unsigned)state.buzzer_volume);
  status_row(69, "Volume", value, state.buzzer_volume == 0U ? slate : neutral);
  status_row(89, "Play", state.buzzer_ready ? "Test sound" : "Unavailable");
  select_row(49 + buzzer_row * 20U);
  page_footer("Dial: Select", "USER: Back");
}

void draw_buzzer_tone()
{
  const auto &tone = device_buzzer_tones[selected_tone];
  char value[24];
  page_header("BUZZER TONE", mint);
  status_row(49, "Preset", tone.name);
  std::snprintf(value, sizeof(value), "%u Hz", (unsigned)tone.frequency_hz);
  status_row(73, "Frequency", value);
  select_row(49);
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
  select_row(53 + rgb_row * 24U);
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
  select_row(57 + uart_row * 16, blue);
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
  select_row(78, blue);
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

void decorate_home(float camera_x)
{
  const auto selected = home->selectIndex;
  page_header("STM32C5", page_tone[selected]);

  const auto icon_width = static_cast<unsigned>(astra::getUIConfig().tilePicWidth);
  for (unsigned i = 0; i < home->getItemNum(); ++i)
  {
    const auto x = static_cast<int>(home->getItemPosition(i).x + camera_x);
    if (x <= -static_cast<int>(icon_width) || x >= static_cast<int>(LCD_WIDTH)) continue;
    accent(x - 4, home_icon_top - 4, icon_width + 8, icon_width + 8, page_tone[i]);
    const auto &label = home->childMenu[i]->title;
    const int width = u8g2_GetStrWidth(&graphics, label.c_str());
    const int label_x = x + (static_cast<int>(icon_width) - width) / 2;
    accent(label_x, 80, width, 16, i == selected ? page_tone[i] : slate);
    if (label_x >= 0 && label_x + width <= static_cast<int>(LCD_WIDTH)) text(label_x, 92, label.c_str());
  }

  page_footer("Turn: Select", "Dial: Open");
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
  const int y = static_cast<int>(launcher.getSelector()->y + launcher.getCamera()->y);
  const int top = std::max<int>(controls_top, y);
  const int end = std::min<int>(footer_line, y + config.listLineHeight);
  accent(0, top, 176, end - top, blue);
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
  auto rect = [&bitmap,width](unsigned x0, unsigned y0, unsigned w, unsigned h)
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
  else if (item == home_fps || item == home_fields)
  {
    rect(5, 30, 30, 2);
    rect(7, 23, 4, 7); rect(14, 17, 4, 13); rect(21, 10, 4, 20); rect(28, 5, 4, 25);
  }
  else
  {
    rect(8, 7, 24, 2); rect(8, 32, 24, 2); rect(8, 7, 2, 27); rect(30, 7, 2, 27);
    rect(15, 4, 10, 5);
    for (unsigned i = 0; i < 5; ++i) rect(13 + i, 19 + i, 3, 2);
    for (unsigned i = 0; i < 9; ++i) rect(18 + i, 24 - i, 3, 2);
  }
  return bitmap;
}

} // namespace

extern "C" void ui_init(void)
{
  (void)HAL::inject(&platform);
  auto &config = astra::getUIConfig();
  config.tileAnimationSpeed = 91;
  config.tileFixedLayout = true;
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
  config.tilePicMargin = 12;
  config.tilePicTopMargin = home_icon_top;
  config.tileSelectBoxWidth = config.tilePicWidth + 2 * config.tileSelectBoxMargin;
  config.tileSelectBoxHeight = config.tilePicHeight + 2 * config.tileSelectBoxMargin;
  config.fadeAnimationSpeed = 0;

  static astra::Tile menu("Device");
  static astra::List ports("UART", icon(home_uart));
  static astra::List outputs("Periph", icon(home_periph));
  static astra::List system("System", icon(home_system));
  static astra::List tests("Tests", icon(home_tests));
  static astra::List demo1("Demo 1", icon(home_demo1)), demo2("Demo 2", icon(home_demo2)), demo3("Demo 3", icon(home_demo3));
  static astra::List fps("FPS", icon(home_fps));
  static astra::List fields("Fields", icon(home_fields));
  static astra::List d1a("Item 1"), d1b("Item 2"), d1c("Item 3"), d1d("Item 4"), d1e("Item 5");
  static astra::List d2a("Item 1"), d2b("Item 2"), d2c("Item 3"), d2d("Item 4"), d2e("Item 5");
  static astra::List d3a("Item 1"), d3b("Item 2"), d3c("Item 3"), d3d("Item 4"), d3e("Item 5");
  static astra::List adc("ADC"), pwm("PWM"), buzzer("Buzzer"), rgb("RGB LED");
  static astra::List u1("USART1"), u2("USART2"), u4("UART4"), u5("UART5");
  home = &menu;
  controls = &outputs;
  uart_menu = &ports;

  menu.addItem(&ports);
  menu.addItem(&outputs);
  menu.addItem(&system);
  menu.addItem(&tests);
  menu.addItem(&demo1);
  menu.addItem(&demo2);
  menu.addItem(&demo3);
  menu.addItem(&fps);
  menu.addItem(&fields);
  for (auto *item : {&d1a, &d1b, &d1c, &d1d, &d1e}) demo1.addItem(item);
  for (auto *item : {&d2a, &d2b, &d2c, &d2d, &d2e}) demo2.addItem(item);
  for (auto *item : {&d3a, &d3b, &d3c, &d3d, &d3e}) demo3.addItem(item);
  demo1.refreshBoundary(0, 3);
  demo2.refreshBoundary(0, 3);
  demo3.refreshBoundary(0, 3);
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
      if (!lab.input(event)) detail = Detail::none;
    }
    else if (back || (enter && detail == Detail::system))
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
      case home_fps:
      case home_fields:
        benchmark_phase = false;
        benchmark_field_odd = false;
        benchmark_interlaced = menu->selectIndex == home_fields;
        fps_since = HAL_GetTick();
        updated_frames = current_fps = 0;
        detail = benchmark_interlaced ? Detail::fps_fields : Detail::fps_benchmark;
        break;
      default: (void)launcher.open(); break;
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
    case Detail::system: return 1U;
    case Detail::fps_benchmark: return 1U;
    case Detail::fps_fields: return 1U;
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
  if (detail_before == Detail::fps_fields && detail == Detail::none)
  {
    benchmark_interlaced = false;
    flushing = false;
    displayed_valid = false;
    slide = Slide::none;
  }
  if ((detail_before == Detail::system || detail_before == Detail::tests || detail_before == Detail::fps_benchmark
       || detail_before == Detail::fps_fields)
      && detail == Detail::none)
  {
    auto *selector = launcher.getSelector();
    const auto &config = astra::getUIConfig();
    selector->x = config.listTextMargin - config.selectorMargin;
    selector->y = controls_top;
    selector->w = 80;
    selector->h = config.listLineHeight;
    selector->inject(home);
  }
  if (detail_before != detail || menu_before != launcher.getCurrentMenu()
      || (detail == Detail::tests && lab_before != lab.page))
  {
    begin_slide(HAL_GetTick(), page_depth() > depth_before ? Slide::enter : Slide::back);
  }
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
  menu_sel_moving = false;
  const uint32_t elapsed = now - last_render;
  const bool redraw = input_pending && elapsed >= input_render_min_ms;
  if (flushing)
  {
    flush_strip();
    return;
  }
  if (detail != Detail::fps_benchmark && detail != Detail::fps_fields && !redraw && elapsed < render_interval_ms) return;
  last_render = now;
  input_pending = false;

  HAL::canvasClear();
  std::memset(colors, neutral, sizeof(colors));
  HAL::setDrawType(1);
  switch (detail)
  {
    case Detail::system: draw_system(); break;
    case Detail::tests: draw_test_lab(); break;
    case Detail::fps_benchmark: draw_fps_benchmark(); break;
    case Detail::fps_fields: draw_fps_benchmark(); break;
    case Detail::adc: draw_adc(); break;
    case Detail::pwm: draw_pwm(); break;
    case Detail::uart_setup: draw_uart_setup(); break;
    case Detail::uart_baud:
    case Detail::uart_format: draw_uart_setting(); break;
    case Detail::uart_traffic: draw_uart_traffic(); break;
    case Detail::duty: draw_level("PWM DUTY", "PC15 1 kHz", mint); break;
    case Detail::buzzer: draw_buzzer(); break;
    case Detail::buzzer_tone: draw_buzzer_tone(); break;
    case Detail::buzzer_volume: draw_level("BUZZER VOLUME", "Software level", mint); break;
    case Detail::rgb: draw_rgb(); break;
    case Detail::rgb_brightness: draw_level("RGB BRIGHTNESS", "LED level", mint); break;
    case Detail::none:
      if (launcher.getCurrentMenu() == home)
      {
        const float camera_x = launcher.getCamera()->x;
        u8g2_SetClipWindow(&graphics, 0, controls_top, LCD_WIDTH, footer_line);
        launcher.update();
        u8g2_SetMaxClipWindow(&graphics);
        decorate_home(camera_x);
      }
      else
      {
        u8g2_SetClipWindow(&graphics, 0, controls_top, LCD_WIDTH, footer_line);
        launcher.update();
        u8g2_SetMaxClipWindow(&graphics);
        if (launcher.getCurrentMenu() == uart_menu) decorate_uart_menu();
        else if (launcher.getCurrentMenu() == controls) decorate_controls();
        else {
          const Tone tone = page_tone[home->selectIndex];
          page_header(launcher.getCurrentMenu()->title.c_str(), tone);
          const int y = static_cast<int>(launcher.getSelector()->y + launcher.getCamera()->y);
          const int top = std::max<int>(controls_top, y);
          const int end = std::min<int>(footer_line, y + astra::getUIConfig().listLineHeight);
          accent(0, top, 176, end - top, tone);
          page_footer("Turn: Select", "USER: Back");
        }
      }
      break;
  }
  compose_slide(HAL_GetTick());
  start_flush();
  if (menu_sel_moving) input_pending = true;
}
