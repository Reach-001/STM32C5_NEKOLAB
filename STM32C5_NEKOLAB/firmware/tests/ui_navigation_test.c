#include "app/ui.c"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t SystemCoreClock = 144000000U;
static uint32_t tick;

uint32_t HAL_GetTick(void)
{
  return tick;
}

static uint16_t frame[LCD_WIDTH * LCD_HEIGHT];
static bool count_field_rows;
static unsigned field_rows[2];

static device_state_t sample = {
  .adc_ready = true,
  .adc_valid = true,
  .pwm_ready = true,
  .pwm_on = false,
  .buzzer_ready = true,
  .rgb_ready = true,
  .key_sound = true,
  .adc_raw = 409,
  .adc_mv = 329,
  .pwm_freq_hz = 1000,
  .buzzer_custom_hz = 4000,
  .rgb_index = 0,
  .rgb_brightness = 10,
  .pwm_duty = 50,
  .buzzer_tone = 1,
  .buzzer_note = 0,
  .buzzer_volume = 60,
  .boot_sound = DEVICE_BOOT_SOUND_DJI,
  .auto_standby = DEVICE_STANDBY_60S,
  .language = DEVICE_LANG_ZH,
  .adc_sample_at = 100
};

static unsigned beep_calls;
static unsigned boot_sound_plays;
static unsigned ui_tick_calls;
static unsigned sched_reset_calls;
static unsigned flash_test_calls;
static bool mock_cn_font_ready;
static bool silent_restore_flag;
static uint16_t saved_count;
static unsigned rgb_next_calls;
static unsigned adc_read_calls;
static unsigned tft_pattern_calls;
static unsigned uart_tx_calls;

const device_buzzer_tone_t device_buzzer_tones[DEVICE_BUZZER_TONE_COUNT] = {
  {"Low", 2600}, {"Mid", 4000}, {"High", 5400}, {"Do-Si", 2093}, {"Custom", 4000}
};

const device_buzzer_tone_t device_buzzer_notes[DEVICE_BUZZER_NOTE_COUNT] = {
  {"Do", 2093}, {"Re", 2349}, {"Mi", 2637}, {"Fa", 2794}, {"Sol", 3136}, {"La", 3520}, {"Si", 3951}
};

const uart_port_info_t uart_ports[UART_PORT_COUNT] = {
  {"USART1", "PA9", "PA10", 1, false},
  {"USART2", "PA11", "PA12", 2, true},
  {"UART4", "PA0", "PA1", 4, false},
  {"UART5", "PB13", "PB12", 5, false}
};

const uint32_t uart_bauds[UART_BAUD_COUNT] = {
  9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600
};

const char *const uart_formats[UART_FORMAT_COUNT] = {"8N1", "8E1", "8O1", "8N2"};

static uart_port_status_t uart_sim[UART_PORT_COUNT] = {
  {.baud = 115200, .format = 0, .enabled = false},
  {.baud = 115200, .format = 0, .enabled = true, .rx_bytes = 42, .tx_bytes = 100, .has_rx = true, .last_rx = 0x55},
  {.baud = 115200, .format = 0, .enabled = false},
  {.baud = 115200, .format = 0, .enabled = false},
};

const device_state_t *device_state(void) { return &sample; }

bool device_execute(device_action_t action)
{
  switch (action)
  {
    case DEVICE_ADC_READ:
      ++adc_read_calls;
      sample.adc_mv = 1650;
      sample.adc_raw = 2048;
      sample.adc_sample_at = tick;
      return true;
    case DEVICE_PWM_ON:
      sample.pwm_on = true;
      return true;
    case DEVICE_PWM_OFF:
      sample.pwm_on = false;
      return true;
    case DEVICE_PWM_TOGGLE:
      sample.pwm_on = !sample.pwm_on;
      return true;
    case DEVICE_BEEP:
      ++beep_calls;
      return true;
    case DEVICE_RGB_NEXT:
      ++rgb_next_calls;
      sample.rgb_index = (uint8_t)((sample.rgb_index + 1U) % 4U);
      return true;
    case DEVICE_TFT_PATTERN:
      ++tft_pattern_calls;
      return true;
    case DEVICE_FLASH_STATUS:
      ++flash_test_calls;
      return true;
    default:
      return true;
  }
}

bool device_set_pwm_duty(uint8_t value) { sample.pwm_duty = value; return true; }
bool device_set_pwm_freq(uint32_t value) { sample.pwm_freq_hz = value; return true; }
bool device_set_buzzer_tone(unsigned value) { sample.buzzer_tone = (uint8_t)value; return true; }
bool device_set_buzzer_note(unsigned value) { sample.buzzer_note = (uint8_t)value; sample.buzzer_tone = DEVICE_BUZZER_TONE_NOTE; return true; }
bool device_set_buzzer_custom_hz(uint16_t value) { sample.buzzer_custom_hz = value; sample.buzzer_tone = DEVICE_BUZZER_TONE_CUSTOM; return true; }
uint16_t device_buzzer_frequency_hz(void)
{
  if (sample.buzzer_tone == DEVICE_BUZZER_TONE_NOTE) return device_buzzer_notes[sample.buzzer_note].frequency_hz;
  if (sample.buzzer_tone == DEVICE_BUZZER_TONE_CUSTOM) return sample.buzzer_custom_hz;
  return device_buzzer_tones[sample.buzzer_tone].frequency_hz;
}
bool device_set_buzzer_volume(uint8_t value) { sample.buzzer_volume = value; return true; }
bool device_set_boot_sound(unsigned preset) { sample.boot_sound = (uint8_t)preset; return true; }
bool device_play_boot_sound(void) { ++boot_sound_plays; return true; }
const char *device_boot_sound_name(unsigned preset)
{
  static const char *const names[DEVICE_BOOT_SOUND_COUNT] = {"Off", "DJI", "Triad", "Ding", "Astra", "ESC"};
  return preset < DEVICE_BOOT_SOUND_COUNT ? names[preset] : "Off";
}
bool device_set_key_sound(bool enabled) { sample.key_sound = enabled; return true; }
bool device_set_auto_standby(unsigned preset) { sample.auto_standby = (uint8_t)preset; return true; }
uint32_t device_auto_standby_ms(void)
{
  static const uint32_t tbl[DEVICE_STANDBY_COUNT] = { 0U, 30000U, 60000U, 120000U };
  return sample.auto_standby < DEVICE_STANDBY_COUNT ? tbl[sample.auto_standby] : 60000U;
}
const char *device_auto_standby_name(unsigned preset)
{
  static const char *const names[DEVICE_STANDBY_COUNT] = { "Off", "30s", "60s", "120s" };
  return preset < DEVICE_STANDBY_COUNT ? names[preset] : "60s";
}
bool device_set_language(unsigned lang) { sample.language = (uint8_t)lang; return true; }
bool device_use_chinese(void) { return sample.language == DEVICE_LANG_ZH && mock_cn_font_ready; }
void device_play_ui_tick(device_ui_tick_t kind) { (void)kind; if (sample.key_sound) ++ui_tick_calls; }
void device_set_silent_restore(bool silent) { silent_restore_flag = silent; }
bool device_save_settings(void) { ++saved_count; return true; }
bool device_reset_settings(void) { saved_count = 0U; return true; }
uint16_t device_settings_saved_count(void) { return saved_count; }
bool device_set_rgb_color(unsigned value) { if (sample.rgb_index != value) { sample.rgb_index = (uint8_t)value; ++rgb_next_calls; } return true; }
bool device_set_rgb_brightness(uint8_t value) { sample.rgb_brightness = value; return true; }

const char *device_rgb_name(unsigned idx)
{
  static const char *const names[4] = {"Red", "Green", "Blue", "Off"};
  return idx < 4U ? names[idx] : "Unknown";
}

uint32_t console_rx_errors(void) { return 0U; }
void console_report(const char *msg) { (void)msg; abort(); }

uart_port_status_t uart_debug_status(unsigned port) { return uart_sim[port]; }

bool uart_debug_enable(unsigned port, bool enabled)
{
  uart_sim[port].enabled = enabled;
  return true;
}

bool uart_debug_set_format(unsigned port, unsigned baud_idx, unsigned format)
{
  uart_sim[port].baud = uart_bauds[baud_idx];
  uart_sim[port].format = (uint8_t)format;
  return true;
}

bool uart_debug_test_tx(unsigned port)
{
  if (!uart_sim[port].enabled) return false;
  ++uart_tx_calls;
  uart_sim[port].tx_bytes += 17U;
  return true;
}

static const ext_flash_info_t mock_flash = {
  .detected = true,
  .jedec = { 0x85U, 0x20U, 0x18U },
  .uid = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88 },
  .capacity_bytes = 16UL * 1024UL * 1024UL,
  .model_name = "PY25Q128HA",
  .test_state = EXT_FLASH_TEST_PASS,
  .test_elapsed_ms = 42U,
  .test_detail = "R/W Verify OK",
};
const ext_flash_info_t *ext_flash_info(void) { return &mock_flash; }

static const uint8_t mock_cjk_glyph[EXT_FONT_MAX_BYTES] = {
  0xFF, 0xFF, 0xF0, 0x80, 0x00, 0x10, 0x80, 0x00, 0x10, 0x9F, 0xFF, 0x90,
  0x90, 0x00, 0x90, 0x90, 0x00, 0x90, 0x9F, 0xFF, 0x90, 0x80, 0x00, 0x10,
  0x80, 0x00, 0x10, 0x9F, 0xFF, 0x90, 0x81, 0x80, 0x10, 0x81, 0x80, 0x10,
  0x81, 0x80, 0x10, 0x81, 0x80, 0x10, 0x80, 0x00, 0x10, 0x80, 0x00, 0x10,
  0x80, 0x00, 0x10, 0x80, 0x00, 0x10, 0x80, 0x00, 0x10, 0xFF, 0xFF, 0xF0,
};
bool ext_font_ready(void) { return mock_cn_font_ready; }
uint32_t ext_font_glyph_count(void) { return mock_cn_font_ready ? 20992U : 0U; }
uint8_t ext_font_width(void) { return 20U; }
uint8_t ext_font_height(void) { return 20U; }
uint8_t ext_font_ascent(void) { return 16U; }
uint8_t ext_font_stride(void) { return 3U; }
const uint8_t *ext_font_get_glyph(uint32_t cp)
{
  return (mock_cn_font_ready && cp >= 0x4E00U && cp <= 0x9FFFU) ? mock_cjk_glyph : NULL;
}

bool tft_dma_enabled(void) { return true; }
bool tft_dma_busy(void) { return false; }
void tft_dma_wait(void) {}

static const sched_task_t mock_tasks[] = {
  { .name = "heartbeat", .period_ms = 500, .runs = 10, .max_us = 1, .total_us = 10, .enabled = true },
  { .name = "input",     .period_ms = 5,   .runs = 200, .max_us = 2, .total_us = 400, .enabled = true },
  { .name = "console",   .period_ms = 0,   .runs = 1000, .max_us = 300, .total_us = 1000, .enabled = true },
  { .name = "device",    .period_ms = 0,   .runs = 1000, .max_us = 6, .total_us = 2000, .enabled = true },
  { .name = "display",   .period_ms = 0,   .runs = 1000, .max_us = 6200, .total_us = 120000, .enabled = true },
};
unsigned sched_task_count(void) { return (unsigned)(sizeof(mock_tasks) / sizeof(mock_tasks[0])); }
const sched_task_t *sched_task_info(unsigned idx) { return idx < sched_task_count() ? &mock_tasks[idx] : NULL; }
uint32_t sched_window_ms(uint32_t now) { (void)now; return 1000U; }
void sched_reset_stats(void) { ++sched_reset_calls; }

bool tft_write_rgb565(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint8_t *bytes)
{
  assert(w > 0U && h > 0U && h <= STRIP_ROWS && x + w <= LCD_WIDTH && y + h <= LCD_HEIGHT);
  if (count_field_rows)
  {
    assert(x == 0U && w == LCD_WIDTH && h == 1U);
    ++field_rows[y % 2U];
  }
  for (unsigned r = 0; r < h; ++r)
  {
    for (unsigned c = 0; c < w; ++c)
    {
      frame[(y + r) * LCD_WIDTH + x + c] = (uint16_t)((bytes[0] << 8U) | bytes[1]);
      bytes += 2;
    }
  }
  return true;
}

bool tft_write_rgb565_async(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint8_t *bytes)
{
  return tft_write_rgb565(x, y, w, h, bytes);
}

static void advance(unsigned ms)
{
  while (ms >= 16U)
  {
    tick += 16U;
    ms -= 16U;
    for (unsigned i = 0; i < 80U; ++i)
      ui_poll(tick, true);
  }
}

static unsigned count_non_bg_pixels(void)
{
  unsigned n = 0U;
  for (unsigned i = 0; i < LCD_WIDTH * LCD_HEIGHT; ++i)
    if (frame[i] != BACKGROUND_RGB565) ++n;
  return n;
}

static void select_root_index(unsigned idx)
{
  assert(in_astra && !astra_is_in_user_item());
  assert(astra_selector.selected_item->parent == astra_get_root_list());
  while (astra_selector.selected_index != idx)
  {
    ui_input(UI_NEXT);
    advance(64);
  }
}

extern void identity_host_reset(const uint32_t uid[3]);
extern void identity_host_inject_otp(const nekolab_otp_record_t *rec, bool locked);

int main(void)
{
  /* 0. Verify STM32C5 NEKOLAB immutable OTP identity & anti-clone traceability */
  const uint32_t uid_a[3] = { 0x11223344UL, 0x55667788UL, 0x00C54201UL };
  const uint32_t uid_b[3] = { 0xAABBCCDDUL, 0x55667788UL, 0x00C54202UL };
  identity_host_reset(uid_a);
  assert(identity_info()->state == IDENTITY_UNPROVISIONED);
  assert(!identity_info()->otp_hw_locked && identity_info()->otp_blank);
  assert(strncmp(identity_info()->sn, "NKL-DEV-", 8) == 0);

  /* Reject wrong UID confirmation token */
  uint16_t hw = 0U;
  assert(identity_parse_hw_rev("v1.0", &hw) && hw == 0x0100U);
  assert(identity_provision_otp("NKL-2611-0001", hw, "FOUNDERS", 20261127U,
                                IDENTITY_FLAG_FOUNDERS, "DEADBEEF") == IDENTITY_BURN_BAD_TOKEN);
  /* Burn with valid UID token -> succeeds & locks OTP permanently */
  assert(identity_provision_otp("NKL-2611-0001", hw, "FOUNDERS", 20261127U,
                                IDENTITY_FLAG_FOUNDERS, identity_info()->uid_token) == IDENTITY_BURN_OK);
  assert(identity_info()->state == IDENTITY_PROVISIONED);
  assert(identity_info()->otp_hw_locked && !identity_info()->otp_blank);
  assert(strcmp(identity_info()->sn, "NKL-2611-0001") == 0);
  /* Double-burn MUST be rejected */
  assert(identity_provision_otp("NKL-2611-9999", hw, "HACK", 20261127U,
                                0U, identity_info()->uid_token) == IDENTITY_BURN_ALREADY_LOCKED);
  /* Anti-clone check: record cloned onto a different 96-bit MCU UID MUST fail validation */
  nekolab_otp_record_t cloned;
  identity_build_record(&cloned, uid_a, "NKL-2611-0001", hw, "FOUNDERS", 20261127U, IDENTITY_FLAG_MFG_PASS);
  identity_host_reset(uid_b);
  identity_host_inject_otp(&cloned, true);
  assert(identity_info()->state == IDENTITY_UID_MISMATCH);
  /* Restore valid provisioned board A for UI tests */
  identity_host_reset(uid_a);
  assert(identity_provision_otp("NKL-2611-0001", hw, "FOUNDERS", 20261127U,
                                IDENTITY_FLAG_FOUNDERS, identity_info()->uid_token) == IDENTITY_BURN_OK);

  ui_init();
  assert(in_astra);
  assert(astra_info_bar.is_running);
  assert(strcmp(astra_info_bar.content, "STM32C5 NEKOLAB") == 0);

  /* Let entrance fan-out and info bar drop in */
  advance(500);
  assert(displayed_valid);
  assert(count_non_bg_pixels() > 500U);
  assert(astra_info_bar.arrived);
  assert(astra_camera.y_camera == 0.0f && astra_camera.y_camera_trg == 0.0f);
  assert(astra_selector.y_selector_trg == (float)LIST_FONT_TOP_MARGIN);

  /* Let welcome info bar expire and retract */
  advance(2000);
  assert(!astra_info_bar.is_running);

  /* 1. Root header title, navigation & wrap-around */
  assert(strcmp(astra_get_root_list()->content, "NEKOLAB") == 0);
  unsigned header_pixels = 0U;
  for (unsigned y = 0; y < LIST_INFO_BAR_HEIGHT; ++y)
    for (unsigned x = 0; x < LCD_WIDTH; ++x)
      if (frame[y * LCD_WIDTH + x] != BACKGROUND_RGB565) ++header_pixels;
  assert(header_pixels > 250U);

  const uint8_t root_count = astra_get_root_list()->child_num;
  assert(root_count == 6U);
  assert(astra_selector.selected_index == 0U);
  ui_input(UI_PREVIOUS);
  assert(astra_selector.selected_index == root_count - 1U);
  ui_input(UI_NEXT);
  assert(astra_selector.selected_index == 0U);

  /* 2. Peripherals submenu: switch, slider (confirm & cancel), buttons, ADC user_item */
  ui_input(UI_ENTER); /* Enter Peripherals */
  advance(400);
  assert(strcmp(astra_selector.selected_item->content, "ADC PA2") == 0);

  /* Enter ADC user_item -> curtain drop & lift */
  ui_input(UI_ENTER);
  assert(!astra_exit_animation_finished);
  advance(900);
  assert(astra_exit_animation_finished);
  assert(astra_is_in_user_item());
  assert(count_non_bg_pixels() > 500U);

  /* Toggle ADC HOLD freeze-frame and AUTO scale inside user_item */
  ui_input(UI_ENTER); /* LIVE -> HOLD */
  assert(adc_hold && astra_info_bar.is_running);
  assert(strstr(astra_info_bar.content, "HOLD") != NULL);
  ui_input(UI_NEXT);  /* 0-3.3V -> AUTO zoom */
  assert(adc_auto_scale && strstr(astra_info_bar.content, "AUTO") != NULL);
  advance(200);
  ui_input(UI_ENTER); /* HOLD -> LIVE (triggers fresh ADC read) */
  assert(!adc_hold && adc_read_calls == 1U);
  advance(200);

  /* Exit ADC user_item via curtain */
  ui_input(UI_BACK);
  assert(!astra_exit_animation_finished);
  advance(900);
  assert(astra_exit_animation_finished);
  assert(!astra_is_in_user_item());

  /* Enter PWM single window: PWM Output / PWM Hz / PWM Duty */
  ui_input(UI_NEXT);
  assert(strcmp(astra_selector.selected_item->content, "PWM") == 0);
  ui_input(UI_ENTER);
  advance(300);
  assert(strcmp(astra_selector.selected_item->content, "PWM Output") == 0);
  assert(!sample.pwm_on);
  ui_input(UI_ENTER);
  assert(sample.pwm_on);
  assert(astra_info_bar.is_running);
  advance(200);

  /* PWM Hz slider: edit by turning dial up/down -> confirm */
  ui_input(UI_NEXT);
  assert(strcmp(astra_selector.selected_item->content, "PWM Hz") == 0);
  assert(sample.pwm_freq_hz == 1000U);
  ui_input(UI_ENTER);
  assert(astra_is_editing_slider());
  ui_input(UI_NEXT); /* 2000 Hz */
  assert(sample.pwm_freq_hz == 2000U);
  ui_input(UI_ENTER); /* confirm */
  assert(!astra_is_editing_slider() && sample.pwm_freq_hz == 2000U);
  assert(astra_info_bar.is_running);

  /* PWM Duty slider: test slow step=1 AND fast encoder acceleration, plus USER cancel */
  ui_input(UI_NEXT);
  assert(strcmp(astra_selector.selected_item->content, "PWM Duty") == 0);
  assert(sample.pwm_duty == 50U);
  ui_input(UI_ENTER);
  assert(astra_is_editing_slider());
  tick += 200U; ui_input(UI_NEXT); /* slow click -> +1 */
  assert(sample.pwm_duty == 51U);
  tick += 200U; ui_input(UI_NEXT); /* slow click -> +1 */
  assert(sample.pwm_duty == 52U);
  tick += 20U;  ui_input(UI_NEXT); /* rapid click -> +10 acceleration! */
  assert(sample.pwm_duty == 62U);
  advance(400);
  ui_input(UI_BACK); /* USER cancels -> restores 50% */
  assert(!astra_is_editing_slider() && sample.pwm_duty == 50U);
  assert(strcmp(astra_info_bar.content, "Canceled") == 0);

  ui_input(UI_ENTER);
  tick += 200U; ui_input(UI_PREVIOUS); /* slow click -> -1 (49%) */
  assert(sample.pwm_duty == 49U);
  ui_input(UI_ENTER);
  assert(!astra_is_editing_slider() && sample.pwm_duty == 49U);
  assert(astra_info_bar.is_running && strstr(astra_info_bar.content, "49%") != NULL);
  advance(400);
  assert(astra_info_bar.arrived);
  advance(1800);
  assert(!astra_info_bar.is_running);
  ui_input(UI_BACK); /* Exit PWM window back to Peripherals */
  advance(300);

  /* Enter flattened Buzzer window: Piano (Do-Si) / Custom Hz / Volume / Boot SFX / Play Beep / Key Sound */
  ui_input(UI_NEXT);
  assert(strcmp(astra_selector.selected_item->content, "Buzzer") == 0);
  ui_input(UI_ENTER);
  advance(300);
  assert(strcmp(astra_selector.selected_item->content, "Piano (Do-Si)") == 0);
  ui_input(UI_ENTER); /* Enter interactive 7-key Piano Easter Egg directly! */
  advance(900);
  assert(astra_is_in_user_item());
  ui_input(UI_NEXT);  /* Do -> Re (strikes key + spawns musical note!) */
  ui_input(UI_NEXT);  /* Re -> Mi */
  ui_input(UI_ENTER); /* Re-strike Mi */
  advance(200);
  assert(sample.buzzer_tone == DEVICE_BUZZER_TONE_NOTE && sample.buzzer_note == 2U);
  assert(device_buzzer_frequency_hz() == 2637U);
  ui_input(UI_BACK);  /* Exit Piano -> saves Mi */
  advance(900);
  assert(!astra_is_in_user_item());

  ui_input(UI_NEXT);  /* Custom Hz (200..8000, step=1 slow, +200 fast) */
  assert(strcmp(astra_selector.selected_item->content, "Custom Hz") == 0);
  ui_input(UI_ENTER);
  tick += 200U; ui_input(UI_NEXT); /* slow: 4000 -> 4001 */
  assert(sample.buzzer_custom_hz == 4001U);
  tick += 25U;  ui_input(UI_NEXT); /* fast: 4001 -> 4201 (+200Hz!) */
  assert(sample.buzzer_custom_hz == 4201U);
  ui_input(UI_ENTER); /* confirm */
  assert(sample.buzzer_tone == DEVICE_BUZZER_TONE_CUSTOM && device_buzzer_frequency_hz() == 4201U);

  ui_input(UI_NEXT);  /* Volume */
  ui_input(UI_NEXT);  /* Boot SFX */
  assert(strcmp(astra_selector.selected_item->content, "Boot SFX") == 0);
  ui_input(UI_ENTER); /* enter edit */
  ui_input(UI_NEXT);  /* DJI -> Triad (previews live) */
  ui_input(UI_NEXT);  /* Triad -> Ding */
  ui_input(UI_ENTER); /* confirm Ding */
  assert(sample.boot_sound == DEVICE_BOOT_SOUND_DING && boot_sound_plays == 2U);
  /* Verify silent cancel on Boot SFX: canceling restores Ding WITHOUT replaying boot sound! */
  ui_input(UI_ENTER);
  ui_input(UI_NEXT);  /* Ding -> Astra (previews live) */
  assert(boot_sound_plays == 3U && sample.boot_sound == DEVICE_BOOT_SOUND_ASTRA);
  ui_input(UI_BACK);  /* cancel -> restores Ding silently */
  assert(sample.boot_sound == DEVICE_BOOT_SOUND_DING && boot_sound_plays == 3U);

  ui_input(UI_NEXT);  /* Play Beep */
  const unsigned beeps_before = beep_calls;
  ui_input(UI_ENTER);
  assert(beep_calls == beeps_before + 1U && astra_info_bar.is_running);
  ui_input(UI_NEXT);  /* Key Sound */
  assert(strcmp(astra_selector.selected_item->content, "Key Sound") == 0);
  ui_input(UI_ENTER); /* toggle OFF */
  assert(!sample.key_sound);
  ui_input(UI_ENTER); /* toggle back ON */
  assert(sample.key_sound);
  ui_input(UI_BACK);  /* Exit Buzzer window */
  advance(300);

  /* Enter RGB LED window: Color / Brightness */
  ui_input(UI_NEXT);
  assert(strcmp(astra_selector.selected_item->content, "RGB LED") == 0);
  ui_input(UI_ENTER);
  advance(300);
  ui_input(UI_ENTER); /* edit Color */
  ui_input(UI_PREVIOUS); /* Red(0) wraps to Off(3) via wrap_enabled! */
  assert(sample.rgb_index == 3U);
  ui_input(UI_NEXT);  /* Off(3) wraps back to Red(0) */
  ui_input(UI_NEXT);  /* Red(0) -> Green(1) */
  ui_input(UI_ENTER); /* confirm */
  assert(sample.rgb_index == 1U);
  ui_input(UI_NEXT);  /* Brightness */
  ui_input(UI_ENTER);
  tick += 200U; ui_input(UI_NEXT); /* slow click: 10 -> 11 */
  ui_input(UI_ENTER);
  assert(sample.rgb_brightness == 11U);
  ui_input(UI_BACK);  /* Exit RGB LED window */
  advance(300);

  /* Enter SPI Flash window and trigger self-test */
  ui_input(UI_NEXT);
  assert(strcmp(astra_selector.selected_item->content, "SPI Flash") == 0);
  ui_input(UI_ENTER);
  advance(900);
  assert(astra_is_in_user_item());
  ui_input(UI_ENTER);
  assert(flash_test_calls == 1U && astra_info_bar.is_running);
  ui_input(UI_BACK);
  advance(900);

  /* Back to root, verify selector returned to Peripherals (index 0) */
  ui_input(UI_BACK);
  advance(400);
  assert(astra_selector.selected_item->parent == astra_get_root_list());
  assert(astra_selector.selected_index == 0U);

  /* Test camera auto-scroll on Root (6 items in 4-row viewport) */
  for (unsigned k = 0; k < 5U; ++k) ui_input(UI_NEXT);
  advance(400);
  assert(astra_camera.y_camera < 0.0f);
  ui_input(UI_NEXT); /* wrap to 0 */
  advance(400);
  assert(astra_camera.y_camera == 0.0f);

  /* 3. UART Ports submenu (Baud & Format adjusted via dial up/down!) */
  select_root_index(1U);
  ui_input(UI_ENTER); /* Enter UART Ports */
  advance(300);
  ui_input(UI_ENTER); /* Enter USART1 */
  advance(300);
  ui_input(UI_ENTER); /* Toggle Enabled ON */
  assert(uart_sim[0].enabled);
  ui_input(UI_NEXT);  /* Baud slider */
  ui_input(UI_ENTER); /* enter edit */
  ui_input(UI_NEXT);  /* 115200 -> 230400 */
  ui_input(UI_ENTER); /* confirm */
  assert(uart_sim[0].baud == 230400U);
  ui_input(UI_NEXT);  /* Format slider */
  ui_input(UI_ENTER); /* enter edit */
  ui_input(UI_NEXT);  /* 8N1 -> 8E1 */
  ui_input(UI_ENTER); /* confirm */
  assert(uart_sim[0].format == 1U);
  ui_input(UI_NEXT);  /* Send Test */
  ui_input(UI_ENTER);
  assert(uart_tx_calls == 1U);
  ui_input(UI_NEXT);  /* Traffic user_item */
  ui_input(UI_ENTER);
  advance(900);
  assert(astra_is_in_user_item());
  ui_input(UI_ENTER); /* Send test from traffic view */
  assert(uart_tx_calls == 2U);
  ui_input(UI_BACK);
  advance(900);
  ui_input(UI_BACK); /* Back to UART Ports */
  ui_input(UI_BACK); /* Back to Root */
  advance(300);

  /* 4. TFT & Bench: Display Test, Full FPS, Interlaced Fields */
  select_root_index(2U);
  ui_input(UI_ENTER); /* Enter TFT & Bench */
  advance(300);
  ui_input(UI_ENTER); /* Color Pattern */
  assert(tft_pattern_calls == 1U);

  ui_input(UI_NEXT); /* Display Test */
  ui_input(UI_ENTER);
  advance(900);
  assert(astra_is_in_user_item());
  for (unsigned m = 0; m < DISPLAY_MODE_COUNT; ++m)
  {
    ui_input(UI_NEXT);
    advance(80);
  }
  ui_input(UI_BACK);
  advance(900);

  /* Full FPS */
  ui_input(UI_NEXT);
  ui_input(UI_ENTER);
  advance(900);
  assert(benchmark_full && astra_exit_animation_finished);
  const unsigned frames_before = updated_frames;
  for (unsigned i = 0; i < 300U; ++i) ui_poll(tick, true);
  assert(updated_frames > frames_before + 1U);
  ui_input(UI_BACK);
  advance(900);
  assert(!benchmark_full);

  /* Interlaced Fields */
  ui_input(UI_NEXT);
  ui_input(UI_ENTER);
  advance(900);
  assert(interlaced_active());
  while (flushing) flush_strip();
  field_rows[0] = field_rows[1] = 0U;
  count_field_rows = true;
  start_flush();
  while (flushing) flush_strip();
  start_flush();
  while (flushing) flush_strip();
  count_field_rows = false;
  assert(field_rows[0] == (LCD_HEIGHT + 1U) / 2U);
  assert(field_rows[1] == LCD_HEIGHT / 2U);
  ui_input(UI_BACK);
  advance(900);
  assert(!benchmark_interlaced);
  ui_input(UI_BACK); /* Back to Root */
  advance(300);

  /* 5. Widget Demo: Info Bar, Pop-Up, Input & Curtain */
  select_root_index(3U);
  ui_input(UI_ENTER);
  advance(300);
  ui_input(UI_ENTER); /* Push Info Bar */
  assert(astra_info_bar.is_running);
  ui_input(UI_NEXT);
  ui_input(UI_ENTER); /* Push Pop-Up */
  assert(astra_pop_up.is_running);
  ui_input(UI_NEXT); /* Demo Switch */
  ui_input(UI_ENTER);
  assert(!demo_switch_val);
  ui_input(UI_NEXT); /* Demo Slider */
  ui_input(UI_NEXT); /* Input & Curtain */
  ui_input(UI_ENTER);
  advance(900);
  assert(astra_is_in_user_item());
  ui_input(UI_NEXT);
  ui_input(UI_PREVIOUS);
  ui_input(UI_ENTER);
  assert(input_cnt_next == 1U && input_cnt_prev == 1U && input_cnt_press == 1U);
  assert(astra_pop_up.is_running);
  ui_input(UI_BACK);
  advance(900);
  ui_input(UI_BACK);
  advance(300);

  /* 6. System & Settings submenu (System Info / Auto Standby / Language) & Modal Confirm Dialog */
  select_root_index(4U);
  assert(strcmp(astra_selector.selected_item->content, "System") == 0);
  ui_input(UI_ENTER); /* Enter System submenu */
  advance(300);
  assert(strcmp(astra_selector.selected_item->content, "System Info") == 0);
  ui_input(UI_ENTER); /* Enter System Info user_item */
  advance(900);
  assert(astra_is_in_user_item() && sys_page == 0U);
  ui_input(UI_ENTER); /* Opens modal Factory Reset dialog (default = Cancel) */
  advance(200);
  assert(astra_dialog_is_open() && astra_dialog.choice == 0);
  ui_input(UI_NEXT);  /* Spring cursor slides to Reset (choice = 1) */
  advance(150);
  assert(astra_dialog.choice == 1);
  ui_input(UI_BACK);  /* Dismiss without resetting */
  advance(350);
  assert(!astra_dialog_is_open());
  ui_input(UI_NEXT);  /* Flip to 2/2 TASK TOP */
  advance(200);
  assert(sys_page == 1U);
  ui_input(UI_ENTER); /* Clear Top stats */
  assert(sched_reset_calls == 1U && astra_info_bar.is_running);
  ui_input(UI_BACK);  /* Exit System Info back to System submenu */
  advance(900);

  /* Enter About / Hardware Traceability page (1/2 SN & OTP LOCKED <-> 2/2 96-bit Silicon UID) */
  ui_input(UI_NEXT);
  assert(strcmp(astra_selector.selected_item->content, "About") == 0);
  ui_input(UI_ENTER);
  advance(900);
  assert(astra_is_in_user_item() && about_page == 0U);
  ui_input(UI_NEXT);  /* Flip to 2/2 TRACE ID */
  advance(150);
  assert(about_page == 1U);
  ui_input(UI_BACK);  /* Exit About back to System submenu */
  advance(900);
  ui_input(UI_BACK);  /* Back to Root */
  advance(300);

  /* Back at root -> Standby Dashboard (in_astra == false) + verify odometer rolling on uptime & ADC */
  ui_input(UI_BACK);
  assert(!in_astra);
  advance(300);
  assert(count_non_bg_pixels() > 400U);
  tick = ((tick / 1000U) + 2U) * 1000U + 50U;
  sample.adc_mv = 2480U;
  ui_poll(tick, true);
  assert(roll_stby_uptime.active && roll_stby_adc_mv.active);
  assert(astra_is_animating());
  advance(400);
  assert(!roll_stby_uptime.active && !roll_stby_adc_mv.active);

  /* Any interaction (e.g. turning dial) on Manual Standby wakes back to Astra UI Lite! */
  ui_input(UI_NEXT);
  assert(in_astra);
  assert(astra_info_bar.is_running);
  advance(500);
  assert(astra_selector.selected_index == 0U);

  /* Verify async event queue decoupling via ui_post_event */
  assert(ui_post_event(UI_NEXT));
  assert(ui_post_event(UI_PREVIOUS));
  assert(ui_is_busy());
  advance(80);
  assert(astra_selector.selected_index == 0U);

  /* Verify UI_HOME jumps directly from deep submenu back to Root */
  select_root_index(0U);
  ui_input(UI_ENTER); /* Peripherals */
  advance(200);
  ui_input(UI_NEXT);  /* PWM */
  ui_input(UI_ENTER); /* Enter PWM */
  advance(200);
  assert(astra_selector.selected_item->parent != astra_get_root_list());
  ui_input(UI_HOME);  /* Long-press USER -> direct to Root! */
  advance(200);
  assert(in_astra && astra_selector.selected_item->parent == astra_get_root_list());
  assert(astra_selector.selected_index == 0U);
  assert(ui_tick_calls > 10U);

  /* Verify Auto Standby enters 2x2 Standby after idle timeout and wakes seamlessly */
  ui_input(UI_NEXT); /* Move to index 1 (UART Ports) */
  advance(200);
  assert(astra_selector.selected_index == 1U);
  tick += 61000U;
  ui_poll(tick, true);
  assert(!in_astra && auto_standby_active);
  advance(200);
  assert(count_non_bg_pixels() > 400U);
  ui_input(UI_NEXT); /* Any interaction wakes right back to index 1 */
  assert(in_astra && !auto_standby_active && astra_selector.selected_index == 1U);

  /* Verify dynamic external-Flash Chinese localization + live EN/ZH switching */
  mock_cn_font_ready = true;
  advance(200);
  assert(strcmp(astra_get_root_list()->child_list_item[0]->content, "外设控制") == 0);
  assert(count_non_bg_pixels() > 500U);
  (void)device_set_language(DEVICE_LANG_EN);
  advance(200);
  assert(strcmp(astra_get_root_list()->child_list_item[0]->content, "Peripherals") == 0);

  /* Verify settings persistence hooks were invoked on confirms */
  assert(saved_count >= 10U);

  printf("All Astra UI Lite navigation, widget, popup, curtain & benchmark tests passed!\n");
  return 0;
}
