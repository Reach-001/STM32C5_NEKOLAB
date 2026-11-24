#include "app/ui.cpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <iterator>

uint32_t SystemCoreClock = 144000000;
static uint32_t tick;
uint32_t HAL_GetTick() { return tick; }

static uint16_t frame[LCD_WIDTH * LCD_HEIGHT];
static bool count_field_rows;
static unsigned field_rows[2];
static device_state_t sample = [] {
    device_state_t s{};
    s.adc_ready=s.adc_valid=s.pwm_ready=s.buzzer_ready=s.rgb_ready=true;
    s.adc_raw=409; s.adc_mv=329; s.pwm_duty=50; s.buzzer_volume=60; s.rgb_brightness=10;
    return s;
}();
const device_buzzer_tone_t device_buzzer_tones[]={{"Low",2600},{"Mid",4000},{"High",5400}};
const uart_port_info_t uart_ports[]={{"USART1","PA9","PA10",1,false},{"USART2","PA11","PA12",2,true},
                                    {"UART4","PA0","PA1",4,false},{"UART5","PB13","PB12",5,false}};
const uint32_t uart_bauds[]={9600,19200,38400,57600,115200,230400,460800,921600};
const char* const uart_formats[]={"8N1","8E1","8O1","8N2"};
extern "C" const device_state_t *device_state() { return &sample; }
extern "C" bool device_execute(device_action_t) { return true; }
extern "C" bool device_set_pwm_duty(uint8_t value) { sample.pwm_duty=value; return true; }
extern "C" bool device_set_buzzer_tone(unsigned value) { sample.buzzer_tone=value; return true; }
extern "C" bool device_set_buzzer_volume(uint8_t value) { sample.buzzer_volume=value; return true; }
extern "C" bool device_set_rgb_brightness(uint8_t value) { sample.rgb_brightness=value; return true; }
extern "C" const char *device_rgb_name(unsigned) { return "Red"; }
extern "C" uint32_t console_rx_errors() { return 0; }
extern "C" void console_report(const char *) { std::abort(); }
extern "C" uart_port_status_t uart_debug_status(unsigned) { uart_port_status_t s{}; s.baud=115200U; return s; }
extern "C" bool uart_debug_enable(unsigned,bool) { return true; }
extern "C" bool uart_debug_set_format(unsigned,unsigned,unsigned) { return true; }
extern "C" bool uart_debug_test_tx(unsigned) { return true; }

extern "C" bool tft_write_rgb565(uint16_t x,uint16_t y,uint16_t w,uint16_t h,const uint8_t *bytes)
{
  assert(w && h && h <= 8U && x+w <= LCD_WIDTH && y+h <= LCD_HEIGHT);
  if (count_field_rows)
  {
    assert(x == 0U && w == LCD_WIDTH && h == 1U);
    ++field_rows[y % 2U];
  }
  for (unsigned r=0; r<h; ++r)
    for (unsigned c=0; c<w; ++c)
    {
      frame[(y+r)*LCD_WIDTH+x+c] = static_cast<uint16_t>((bytes[0]<<8) | bytes[1]);
      bytes += 2;
    }
  return true;
}

static void advance(unsigned duration)
{
  while (duration >= 20)
  {
    tick += 20;
    duration -= 20;
    for (unsigned i=0; i<150; ++i) ui_poll(tick, true);
  }
}

static unsigned verified;
static void transition(ui_event_t event, Slide expected)
{
  ui_input(event);
  assert(slide==expected);
  advance(80);
  assert(slide==expected);
  advance(680);
  assert(slide==Slide::none && displayed_valid);
  ++verified;
}

static void move(ui_event_t event)
{
  ui_input(event);
  assert(slide==Slide::none);
  advance(380);
}

static void expect_lab(ui_lab::Page page)
{
  assert(detail == Detail::tests);
  assert(lab.page == page);
  assert(page_depth() == ui_lab::info(page).depth);
}

static uint16_t pixel(unsigned x, unsigned y)
{
  return frame[y * LCD_WIDTH + x];
}

static bool header_has_tone(Tone tone)
{
  for (unsigned y = 0; y <= header_line; ++y)
    for (unsigned x = 0; x < LCD_WIDTH; ++x)
      if (pixel(x, y) == foreground[tone]) return true;
  return false;
}

static void check_home()
{
  const char *const labels[] = {"UART", "Periph", "System", "Tests"};
  assert(home->getItemNum() == home_count);
  for (unsigned i = 0; i < 4U; ++i)
  {
    const auto x = static_cast<unsigned>(home->getItemPosition(i).x);
    assert(home->childMenu[i]->title == labels[i]);
    assert(x == 10 + i * 60);
    unsigned colored_pixels = 0;
    for (unsigned y = home_icon_top; y < home_icon_top + 40; ++y)
      for (unsigned j = x; j < x + 40; ++j)
        colored_pixels += pixel(j, y) == foreground[page_tone[i]];
    assert(colored_pixels > 20U);
  }
}

int main()
{
  ui_init();
  advance(600);
  check_home();
  for (unsigned i = 1; i < home_count; ++i)
  {
    move(UI_NEXT);
    assert(home->selectIndex == i);
  }
  move(UI_NEXT);
  assert(home->selectIndex == home_fields);
  transition(UI_ENTER, Slide::enter);
  assert(detail == Detail::fps_fields && benchmark_interlaced);
  while (flushing) flush_strip();
  field_rows[0] = field_rows[1] = 0;
  count_field_rows = true;
  start_flush();
  while (flushing) flush_strip();
  start_flush();
  while (flushing) flush_strip();
  count_field_rows = false;
  assert(field_rows[0] == (LCD_HEIGHT + 1U) / 2U);
  assert(field_rows[1] == LCD_HEIGHT / 2U);
  ui_input(UI_BACK);
  assert(detail == Detail::none && !benchmark_interlaced && !displayed_valid);
  advance(760);
  assert(displayed_valid);
  move(UI_PREVIOUS);
  assert(home->selectIndex == home_fps);
  transition(UI_ENTER, Slide::enter);
  assert(detail == Detail::fps_benchmark);
  const unsigned frames_before = updated_frames;
  for (unsigned i = 0; i < 150U; ++i) ui_poll(tick, true);
  assert(updated_frames > frames_before + 1U);
  advance(1200);
  assert(current_fps > 0U);
  transition(UI_BACK, Slide::back);
  for (unsigned i = home_fps; i > 0U; --i) move(UI_PREVIOUS);
  for (unsigned i = 0; i < home_demo3; ++i) move(UI_NEXT);
  assert(home->selectIndex == home_demo3);
  assert(launcher.getCamera()->x < -100.0f);
  for (unsigned demo = home_demo3; demo >= home_demo1; --demo)
  {
    assert(home->selectIndex == demo);
    const float home_x = launcher.getCamera()->xTrg;
    transition(UI_ENTER, Slide::enter);
    for (unsigned i = 0; i < 4U; ++i) move(UI_NEXT);
    assert(launcher.getCurrentMenu()->selectIndex == 4U);
    ui_input(UI_BACK);
    assert(slide == Slide::back);
    assert(launcher.getCamera()->x == home_x && launcher.getCamera()->y == 0.0f);
    for (unsigned i = 0; i < 20U; ++i)
    {
      advance(20);
      assert(launcher.getCamera()->x == home_x && launcher.getCamera()->y == 0.0f);
    }
    if (demo != home_demo1) move(UI_PREVIOUS);
  }
  move(UI_NEXT);
  move(UI_NEXT);
  const float right_window = launcher.getCamera()->xTrg;
  for (unsigned i = home_demo3; i > 0U; --i)
  {
    move(UI_PREVIOUS);
    assert(home->selectIndex == i - 1U);
    if (i >= 4U) assert(launcher.getCamera()->xTrg == right_window);
    else assert(launcher.getCamera()->xTrg > right_window);
  }
  move(UI_PREVIOUS);
  assert(home->selectIndex == home_uart);
  transition(UI_ENTER,Slide::enter); // UART list
  assert(header_has_tone(blue));
  transition(UI_ENTER,Slide::enter); // USART1
  assert(header_has_tone(blue));
  move(UI_ENTER);                  // Toggle stays on the page
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // Baud
  transition(UI_ENTER,Slide::back);  // Apply
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // Format
  transition(UI_BACK,Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // Traffic
  move(UI_ENTER);                  // Test TX stays on the page
  transition(UI_BACK,Slide::back);   // Traffic -> Setup
  transition(UI_BACK,Slide::back);   // Setup -> UART list
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // Console monitor
  transition(UI_BACK,Slide::back);   // Monitor -> UART list
  transition(UI_BACK,Slide::back);   // UART list -> Home
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // Periph
  transition(UI_ENTER,Slide::enter); // ADC
  move(UI_ENTER);                   // ADC read in place
  transition(UI_BACK,Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // PWM
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // Duty
  transition(UI_ENTER,Slide::back);
  transition(UI_BACK,Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // Buzzer
  assert(header_has_tone(mint));
  transition(UI_ENTER,Slide::enter); // Tone
  assert(header_has_tone(mint));
  transition(UI_ENTER,Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // Volume
  transition(UI_BACK,Slide::back);
  transition(UI_BACK,Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // RGB
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // Brightness
  transition(UI_ENTER,Slide::back);
  transition(UI_BACK,Slide::back);
  transition(UI_BACK,Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER,Slide::enter); // System
  assert(detail == Detail::system);
  assert(header_has_tone(amber));
  ui_input(UI_BACK);
  assert(slide == Slide::back);
  assert(launcher.getSelector()->x != launcher.getSelector()->xTrg);
  advance(760);
  assert(home->selectIndex == home_system);
  move(UI_NEXT);
  assert(home->selectIndex == home_tests);
  transition(UI_ENTER, Slide::enter); // Home -> Tests
  using ui_lab::Page;
  expect_lab(Page::root);
  assert(header_has_tone(rose));

  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::display);
  assert(header_has_tone(rose));
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::colors);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::red);
  assert(pixel(0, transition_top) == 0xF800 && pixel(LCD_WIDTH - 1, footer_line - 1) == 0xF800);
  transition(UI_BACK, Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::green);
  assert(pixel(120, 69) == 0x07E0);
  transition(UI_BACK, Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::blue);
  assert(pixel(120, 69) == 0x001F);
  transition(UI_BACK, Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::white);
  assert(pixel(120, 69) == 0xFFFF);
  transition(UI_BACK, Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::black);
  assert(pixel(120, 69) == 0);
  transition(UI_BACK, Slide::back);
  assert(lab.cursor() == 4);
  transition(UI_BACK, Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::gray);
  for (unsigned i = 0; i < gray_steps; ++i)
  {
    assert(pixel(i * 16 + 8, 60) == foreground[gray_base + i]);
    if (i > 0) assert(pixel(i * 16 + 8, 60) > pixel(i * 16 - 8, 60));
  }
  transition(UI_BACK, Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::grid);
  assert(pixel(0, transition_top) == foreground[neutral]);
  assert(pixel(16, 60) == foreground[neutral]);
  assert(pixel(18, 61) == background);
  transition(UI_BACK, Slide::back);
  transition(UI_BACK, Slide::back);

  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::input);
  move(UI_NEXT);
  move(UI_PREVIOUS);
  move(UI_ENTER);
  assert(lab.next == 1 && lab.previous == 1 && lab.pressed == 1);
  transition(UI_BACK, Slide::back);
  transition(UI_ENTER, Slide::enter);
  assert(lab.next == 0 && lab.previous == 0 && lab.pressed == 0);
  transition(UI_BACK, Slide::back);

  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::widgets);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::basic);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::toggle);
  move(UI_ENTER);
  assert(lab.enabled);
  transition(UI_BACK, Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::slider);
  for (unsigned i = 0; i < 15; ++i) move(UI_NEXT);
  assert(lab.level == 100U);
  for (unsigned i = 0; i < 25; ++i) move(UI_PREVIOUS);
  assert(lab.level == 0U);
  move(UI_ENTER);
  assert(lab.level == 50U);
  transition(UI_BACK, Slide::back);
  assert(lab.cursor() == 1U);
  transition(UI_BACK, Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::dialog);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::result);
  assert(!lab.confirmed);
  transition(UI_BACK, Slide::back);
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  assert(lab.confirmed);
  transition(UI_BACK, Slide::back);
  transition(UI_BACK, Slide::back);
  transition(UI_BACK, Slide::back);

  // Back out halfway through a transition and check the destination still settles.
  ui_input(UI_ENTER);
  assert(slide == Slide::enter);
  advance(60);
  ui_input(UI_BACK);
  assert(slide == Slide::back);
  advance(680);
  expect_lab(Page::root);
  assert(slide == Slide::none);

  ui_input(UI_BACK); // Tests -> Home
  assert(slide == Slide::back);
  assert(launcher.getSelector()->x != launcher.getSelector()->xTrg);
  advance(760);
  assert(launcher.getCurrentMenu() == home && detail == Detail::none);
  assert(home->selectIndex == home_tests);
  advance(760);
  check_home();

  std::memset(canvas, 0xFF, sizeof(canvas));
  std::memset(colors, neutral, sizeof(colors));
  accent(0, 32, 8, 4, test_red);
  accent(0, 36, 8, 4, test_blue);
  start_flush();
  while (flushing) flush_strip();
  assert(pixel(2, 33) == foreground[test_red]);
  assert(pixel(2, 37) == foreground[test_blue]);
  accent(0, 36, 8, 4, test_green);
  start_flush();
  while (flushing) flush_strip();
  assert(pixel(2, 33) == foreground[test_red]);
  assert(pixel(2, 37) == foreground[test_green]);
  assert(pixel(2, LCD_HEIGHT - 1) == foreground[neutral]);
  std::printf("Passed %u page transitions, test controls, full RGB565 colors and interrupted navigation.\n", verified);
}
