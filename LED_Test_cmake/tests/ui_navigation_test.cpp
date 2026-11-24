#include "app/ui.cpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <iterator>

uint32_t SystemCoreClock = 144000000;
static uint32_t tick;
uint32_t HAL_GetTick() { return tick; }

static uint16_t frame[LCD_WIDTH * LCD_HEIGHT];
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
  assert(w && h && h <= 4U && x+w <= LCD_WIDTH && y+h <= LCD_HEIGHT);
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

/* Test Lab 的选中框应当缓动而不是瞬间跳行：60ms 中途仍处于两行之间 */
static void check_selector_eases()
{
  const float from = menu_sel_y;
  ui_input(UI_NEXT);
  assert(menu_sel_y == from);        // 首次绘制前尚未缓动
  advance(60);
  assert(menu_sel_y > from);         // 已经开始移动
  assert(menu_sel_y < 57.0f);        // 但还没有直接跳到第二项
  advance(1000);
  assert(menu_sel_y == 57.0f);       // 最终落位在第二项
}

static Tone tile_tone(unsigned i) { return theme_palettes[theme_index][i]; }

/* 首页一屏 4 个磁贴，其余靠自排坐标滑动；选中项名称固定居中 */
static void check_home()
{
  const char *const labels[] = {"UART", "Periph", "System", "Tests", "Theme", "Scope", "Timer"};
  assert(home->getItemNum() == home_count);
  assert(home->getItemNum() == sizeof(labels) / sizeof(labels[0]));
  for (unsigned i = 0; i < home_count; ++i)
    assert(home->childMenu[i]->title == labels[i]);
}

/* 选中第 index 个入口后，确认它被排进一屏且颜色正确 */
static void check_home_tile(unsigned index)
{
  assert(home->selectIndex == index);
  const auto &config = astra::getUIConfig();
  const float x = static_cast<float>(home_tile_target(index));
  assert(x >= 0 && x + config.tilePicWidth <= LCD_WIDTH);
  unsigned colored = 0;
  for (unsigned y = home_icon_top + 2; y < home_icon_top + 38; ++y)
    for (int j = static_cast<int>(x) + 2; j < static_cast<int>(x) + 38; ++j)
      colored += pixel(j, y) == foreground[tile_tone(index)];
  assert(colored > 20U);
}

int main()
{
  ui_init();
  advance(600);
  check_home();
  // 逐个选中 7 个入口，确认自排坐标把选中项排进一屏
  for (unsigned i = 0; i < home_count; ++i)
  {
    if (i != 0U) move(UI_NEXT);
    assert(home->selectIndex == i);
    check_home_tile(i);
  }
  // 再逐项退回，首项应停在 UART
  for (unsigned i = home_count - 1U; i > 0U; --i)
  {
    move(UI_PREVIOUS);
    assert(home->selectIndex == i - 1U);
  }
  assert(home->selectIndex == home_uart);
  transition(UI_ENTER,Slide::enter); // UART list
  transition(UI_ENTER,Slide::enter); // USART1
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
  transition(UI_ENTER,Slide::enter); // Tone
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
  transition(UI_BACK, Slide::back);
  assert(home->selectIndex == home_system);
  move(UI_NEXT);
  assert(home->selectIndex == home_tests);
  transition(UI_ENTER, Slide::enter); // Home -> Tests
  using ui_lab::Page;
  expect_lab(Page::root);
  check_selector_eases();             // 首项 -> 第二项，选中框缓动
  move(UI_PREVIOUS);
  assert(lab.cursor() == 0U);

  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::display);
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

  /* —— 新增组件：Toggles 分类 —— */
  move(UI_NEXT);                       // Widgets -> Toggles
  assert(lab.cursor() == 3U);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::toggles);

  // Check list：勾选位独立保存，短按切换
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::checklist);
  assert(lab.checks == 0b0101);
  transition(UI_BACK, Slide::back);

  // Option row：旋转按 10% 调整，短按复位到 50
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::options);
  const uint8_t before = lab.value;
  move(UI_NEXT);
  assert(lab.value == std::min<unsigned>(100U, before + 10U));
  move(UI_ENTER);
  assert(lab.value == 50U);
  transition(UI_BACK, Slide::back);

  // Radio set：旋转移动焦点，短按选中
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::radio);
  move(UI_NEXT);
  assert(lab.cursor() == 1U);
  move(UI_ENTER);
  assert(lab.radio == 1U);
  transition(UI_BACK, Slide::back);
  transition(UI_BACK, Slide::back);
  assert(lab.cursor() == 3U);

  /* —— 新增组件：Animated 分类 —— */
  move(UI_NEXT);
  assert(lab.cursor() == 4U);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::animated);

  // Progress：自动推进，短按暂停后数值不再变化
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::progress);
  const uint8_t auto_before = lab.value;
  advance(400);
  assert(lab.value != auto_before);
  move(UI_ENTER);                     // 暂停
  const uint8_t held = lab.value;
  advance(400);
  assert(lab.value == held);
  move(UI_ENTER);                     // 继续
  advance(200);
  assert(lab.value != held);
  transition(UI_BACK, Slide::back);

  // Stepper：每次 +5，满 100 后再按回到 0
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::stepper);
  lab.value = 100U;
  move(UI_ENTER);
  assert(lab.value == 0U);
  transition(UI_BACK, Slide::back);

  // Bars：暂停后经过时间冻结
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);
  expect_lab(Page::bars);
  advance(200);
  move(UI_ENTER);                     // 暂停
  const uint32_t frozen_at = bar_since;
  advance(300);
  assert(bar_since == frozen_at);     // 基准时刻冻结，经过时间不变
  move(UI_ENTER);                     // 继续
  advance(100);
  assert(bar_since != frozen_at);     // 继续后基准时刻被重新对齐
  transition(UI_BACK, Slide::back);
  transition(UI_BACK, Slide::back);
  assert(lab.cursor() == 4U);

  // 根页退回首页，再从首页进入 Tests 做「过渡中途打断」测试
  transition(UI_BACK, Slide::back); // Tests -> Home
  assert(launcher.getCurrentMenu() == home && detail == Detail::none);
  assert(home->selectIndex == home_tests);
  advance(760);
  check_home();

  // Back out halfway through a transition and check the destination still settles.
  transition(UI_ENTER, Slide::enter); // Home -> Tests
  expect_lab(Page::root);
  ui_input(UI_ENTER);
  assert(slide == Slide::enter);
  advance(60);
  ui_input(UI_BACK);
  assert(slide == Slide::back);
  advance(680);
  expect_lab(Page::root);
  assert(slide == Slide::none);

  transition(UI_BACK, Slide::back); // Tests -> Home
  assert(home->selectIndex == home_tests);

  /* —— 首页新增入口：Theme / Scope / Timer —— */
  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);   // Theme
  assert(detail == Detail::theme);
  const unsigned before_theme = theme_index;
  move(UI_NEXT);
  assert(theme_index != before_theme);  // 配色确实换了
  transition(UI_BACK, Slide::back);

  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);   // Scope
  assert(detail == Detail::scope);
  advance(300);
  transition(UI_BACK, Slide::back);

  move(UI_NEXT);
  transition(UI_ENTER, Slide::enter);   // Timer
  assert(detail == Detail::timer);
  move(UI_ENTER);                       // 开始
  assert(timer_running);
  advance(300);
  const uint32_t running_value = timer_value(HAL_GetTick());
  assert(running_value >= 200U);
  move(UI_ENTER);                       // 暂停
  assert(!timer_running);
  const uint32_t paused_value = timer_value(HAL_GetTick());
  advance(200);
  assert(timer_value(HAL_GetTick()) == paused_value);   // 暂停后不再走
  transition(UI_BACK, Slide::back);

  /* 从自绘页退出时，首页选框应当从列表行尺寸形变回磁贴尺寸 */
  move(UI_PREVIOUS);                    // 回到 Scope
  ui_input(UI_ENTER);
  assert(slide == Slide::enter);
  advance(700);
  ui_input(UI_BACK);
  assert(slide == Slide::back);
  assert(hsel_h < 40.0f);               // 刚退出时还是列表行的矮框
  advance(120);
  assert(hsel_h > 20.0f && hsel_h < 46.0f);   // 中途正在长高
  advance(680);
  assert(hsel_h >= 45.5f && hsel_w >= 45.5f); // 最终长成磁贴框
  ++verified;

  std::printf("Passed %u page transitions, test controls, full RGB565 colors and interrupted navigation.\n", verified);
}
