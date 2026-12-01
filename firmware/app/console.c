#include "console.h"
#include "device.h"
#include "ext_flash.h"
#include "ext_font.h"
#include "identity.h"
#include "scheduler.h"
#include "tft_test.h"
#include "ui.h"
#include "uart_debug.h"
#include "embedded_cli.h"
#include "main.h"
#include "stm32c5xx_ll_usart.h"

#include <stdio.h>
#include <string.h>

enum { RX_SIZE = 512, TX_SIZE = 2048, CLI_SIZE = 1536, POLL_BUDGET = 96 };
static uint8_t rx_buffer[RX_SIZE], tx_buffer[TX_SIZE];
static volatile uint16_t rx_read, rx_write;
static volatile uint32_t rx_errors, received_total;
static volatile uint8_t last_received;
static uint32_t transmitted_total;
static uint16_t tx_read, tx_write;
static uint32_t tx_dropped;
static CLI_UINT cli_storage[BYTES_TO_CLI_UINTS(CLI_SIZE)];
static EmbeddedCli *terminal;
static uint32_t handled_errors;
static bool discard_line;

/* Binary external-Flash upload state machine ('flash upload'). */
enum { UPLOAD_HDR_BYTES = 12U, UPLOAD_MAX_PAYLOAD = 256U, UPLOAD_TIMEOUT_MS = 10000U };
static bool upload_active;
static uint8_t upload_state; /* 0=sync0(0xAA), 1=sync1(0x55), 2=hdr(10B), 3=payload */
static uint8_t upload_hdr[10];
static uint8_t upload_payload[UPLOAD_MAX_PAYLOAD];
static uint16_t upload_pos;
static uint32_t upload_addr;
static uint16_t upload_len;
static uint32_t upload_crc;
static uint32_t upload_last_rx_at;

static uint32_t upload_crc32_calc(uint32_t addr, uint16_t len, const uint8_t *payload)
{
  uint8_t meta[6] = {
    (uint8_t)addr, (uint8_t)(addr >> 8U), (uint8_t)(addr >> 16U), (uint8_t)(addr >> 24U),
    (uint8_t)len, (uint8_t)(len >> 8U),
  };
  uint32_t crc = 0xFFFFFFFFUL;
  for (size_t i = 0; i < sizeof(meta); ++i)
  {
    crc ^= meta[i];
    for (unsigned b = 0; b < 8U; ++b)
      crc = (crc >> 1U) ^ (0xEDB88320UL & (uint32_t)-(int32_t)(crc & 1U));
  }
  for (size_t i = 0; i < len; ++i)
  {
    crc ^= payload[i];
    for (unsigned b = 0; b < 8U; ++b)
      crc = (crc >> 1U) ^ (0xEDB88320UL & (uint32_t)-(int32_t)(crc & 1U));
  }
  return ~crc;
}

static void uart_send_raw_byte(uint8_t b)
{
  const uint16_t next = (tx_write + 1U) % TX_SIZE;
  if (next != tx_read)
  {
    tx_buffer[tx_write] = b;
    tx_write = next;
  }
}

static void upload_feed_byte(uint8_t ch, uint32_t now)
{
  upload_last_rx_at = now;
  if (upload_state == 0U)
  {
    if (ch == 0xAAU) upload_state = 1U;
    return;
  }
  if (upload_state == 1U)
  {
    upload_state = (ch == 0x55U) ? 2U : ((ch == 0xAAU) ? 1U : 0U);
    upload_pos = 0U;
    return;
  }
  if (upload_state == 2U)
  {
    upload_hdr[upload_pos++] = ch;
    if (upload_pos < 10U) return;

    upload_addr = (uint32_t)upload_hdr[0]
                | ((uint32_t)upload_hdr[1] << 8U)
                | ((uint32_t)upload_hdr[2] << 16U)
                | ((uint32_t)upload_hdr[3] << 24U);
    upload_len  = (uint16_t)upload_hdr[4] | ((uint16_t)upload_hdr[5] << 8U);
    upload_crc  = (uint32_t)upload_hdr[6]
                | ((uint32_t)upload_hdr[7] << 8U)
                | ((uint32_t)upload_hdr[8] << 16U)
                | ((uint32_t)upload_hdr[9] << 24U);

    if (upload_len > UPLOAD_MAX_PAYLOAD)
    {
      uart_send_raw_byte('E');
      upload_state = 0U;
      return;
    }
    if (upload_len == 0U)
    {
      const uint32_t calc = upload_crc32_calc(upload_addr, 0U, upload_payload);
      upload_state = 0U;
      if (calc == upload_crc)
      {
        upload_active = false;
        (void)ext_font_init();
        uart_send_raw_byte('D');
      }
      else
      {
        uart_send_raw_byte('E');
      }
      return;
    }
    upload_pos = 0U;
    upload_state = 3U;
    return;
  }

  /* upload_state == 3: receiving payload */
  upload_payload[upload_pos++] = ch;
  if (upload_pos < upload_len) return;
  upload_state = 0U;

  const ext_flash_info_t *fl = ext_flash_info();
  const uint32_t safe_limit = (fl->capacity_bytes > 4096U) ? (fl->capacity_bytes - 4096U) : 0U;
  if (upload_crc32_calc(upload_addr, upload_len, upload_payload) != upload_crc
      || upload_addr >= safe_limit || upload_len > safe_limit - upload_addr)
  {
    uart_send_raw_byte('E');
    return;
  }

  bool ok = true;
  if ((upload_addr & 0xFFFU) == 0U)
  {
    ok = ext_flash_erase_sector_sync(upload_addr);
  }
  if (ok)
  {
    ok = ext_flash_write_page_sync(upload_addr, upload_payload, upload_len);
  }
  uart_send_raw_byte(ok ? 'K' : 'E');
}

static void uart_output(EmbeddedCli *cli, char ch)
{
  (void)cli;
  const uint16_t next = (tx_write + 1U) % TX_SIZE;
  if (next == tx_read)
  {
    ++tx_dropped;
    return;
  }
  tx_buffer[tx_write] = (uint8_t)ch;
  tx_write = next;
}

void console_report(const char *message)
{
  if (terminal != NULL)
  {
    embeddedCliPrint(terminal, message);
  }
}

uint32_t console_rx_errors(void)
{
  return rx_errors;
}

void console_uart_counts(uint32_t *rx, uint32_t *tx, uint8_t *last)
{
  const uint32_t irq_state = __get_PRIMASK();
  __disable_irq();
  *rx = received_total;
  *tx = transmitted_total;
  *last = last_received;
  __set_PRIMASK(irq_state);
}

void USART2_IRQHandler(void)
{
  if (LL_USART_IsActiveFlag_ORE(USART2) != 0U)
  {
    LL_USART_ClearFlag_ORE(USART2);
    ++rx_errors;
  }
  while (LL_USART_IsActiveFlag_RXNE_RXFNE(USART2) != 0U)
  {
    const uint8_t ch = LL_USART_ReceiveData8(USART2);
    last_received = ch;
    ++received_total;
    const uint16_t next = (rx_write + 1U) % RX_SIZE;
    if (next == rx_read)
    {
      ++rx_errors;
      continue;
    }
    rx_buffer[rx_write] = ch;
    __DMB();
    rx_write = next;
  }
}

static void print_status(EmbeddedCli *cli)
{
  const device_state_t *s = device_state();
  const identity_info_t *id = identity_info();
  char line[120];
  (void)snprintf(line, sizeof(line), "%s | %s+%s | SN:%s | %lu MHz | up %lu s",
                 NEKOLAB_PRODUCT_NAME, NEKOLAB_FW_VERSION, NEKOLAB_GIT_HASH, id->sn,
                 (unsigned long)(SystemCoreClock / 1000000U), (unsigned long)(HAL_GetTick() / 1000U));
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "PWM: %s (%u%%) | RGB: %u | buzzer: %s",
                 s->pwm_ready ? (s->pwm_on ? "ON" : "OFF") : "unavailable",
                 (unsigned)s->pwm_duty, (unsigned)s->rgb_index, s->buzzer_ready ? "ready" : "unavailable");
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "Buzzer tone: %s | volume: %u%% | RGB brightness: %u%%",
                 device_buzzer_tones[s->buzzer_tone].name, (unsigned)s->buzzer_volume,
                 (unsigned)s->rgb_brightness);
  embeddedCliPrint(cli, line);
  if (s->adc_valid)
  {
    (void)snprintf(line, sizeof(line), "ADC PA2: %u/4095 (%u mV, VREF %u mV)",
                   (unsigned)s->adc_raw, (unsigned)s->adc_mv, (unsigned)s->adc_vdda_mv);
    embeddedCliPrint(cli, line);
  }
  else
  {
    embeddedCliPrint(cli, "ADC PA2: unavailable");
  }
  const ext_flash_info_t *fl = ext_flash_info();
  (void)snprintf(line, sizeof(line), "SPI1 DMA: %s | Flash: %s (%luMB) | UART err: %lu drop: %lu",
                 tft_dma_enabled() ? "ON" : "OFF", fl->model_name,
                 (unsigned long)(fl->capacity_bytes >> 20U),
                 (unsigned long)rx_errors, (unsigned long)tx_dropped);
  embeddedCliPrint(cli, line);
}

static void print_events(EmbeddedCli *cli)
{
  device_event_t event;
  char line[72];
  for (unsigned i = 0; i < 12 && device_read_event(i, &event); ++i)
  {
    (void)snprintf(line, sizeof(line), "%8lu ms  %-13s %s  %d", (unsigned long)event.time_ms,
                   device_action_name(event.action), event.success ? "OK" : "FAIL", event.value);
    embeddedCliPrint(cli, line);
  }
}

enum { CMD_STATUS, CMD_ID, CMD_ADC, CMD_PWM, CMD_LOG, CMD_BEEP, CMD_RGB, CMD_TFT, CMD_FLASH,
       CMD_PATTERN, CMD_PWM_TOGGLE, CMD_UI, CMD_UART, CMD_TOP };

static void print_flash(EmbeddedCli *cli)
{
  const ext_flash_info_t *fl = ext_flash_info();
  char line[96];
  if (!fl->detected)
  {
    (void)snprintf(line, sizeof(line), "SPI2 Flash: NOT DETECTED (JEDEC %02X %02X %02X)",
                   (unsigned)fl->jedec[0], (unsigned)fl->jedec[1], (unsigned)fl->jedec[2]);
    embeddedCliPrint(cli, line);
    return;
  }
  (void)snprintf(line, sizeof(line), "SPI2 Flash: %s | %lu MiB | JEDEC %02X %02X %02X",
                 fl->model_name, (unsigned long)(fl->capacity_bytes >> 20U),
                 (unsigned)fl->jedec[0], (unsigned)fl->jedec[1], (unsigned)fl->jedec[2]);
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "UID: %02X%02X%02X%02X%02X%02X%02X%02X",
                 (unsigned)fl->uid[0], (unsigned)fl->uid[1], (unsigned)fl->uid[2], (unsigned)fl->uid[3],
                 (unsigned)fl->uid[4], (unsigned)fl->uid[5], (unsigned)fl->uid[6], (unsigned)fl->uid[7]);
  embeddedCliPrint(cli, line);
  const char *st = (fl->test_state == EXT_FLASH_TEST_PASS) ? "PASS"
                 : (fl->test_state == EXT_FLASH_TEST_FAIL) ? "FAIL"
                 : (fl->test_state == EXT_FLASH_TEST_RUNNING) ? "RUNNING" : "IDLE";
  (void)snprintf(line, sizeof(line), "Self-test: %s (%s, %lu ms) | CN Font: %s (%lu)",
                 st, fl->test_detail ? fl->test_detail : "-", (unsigned long)fl->test_elapsed_ms,
                 ext_font_ready() ? "OK" : "NONE", (unsigned long)ext_font_glyph_count());
  embeddedCliPrint(cli, line);
}

static void print_top(EmbeddedCli *cli, bool reset)
{
  if (reset)
  {
    sched_reset_stats();
    embeddedCliPrint(cli, "Scheduler stats reset.");
    return;
  }
  const uint32_t win_ms = sched_window_ms(HAL_GetTick());
  char line[76];
  embeddedCliPrint(cli, "TASK       PER(ms)   RUNS     LAST(us)  MAX(us)  CPU%");
  for (unsigned i = 0; i < sched_task_count(); ++i)
  {
    const sched_task_t *t = sched_task_info(i);
    if (t == NULL) continue;
    const uint32_t cpu_x10 = (uint32_t)(t->total_us / win_ms); /* us / (ms*1000) * 1000 = per-mille = % * 10 */
    (void)snprintf(line, sizeof(line), "%-10s %7lu %8lu %8lu %8lu  %lu.%lu%%",
                   t->name, (unsigned long)t->period_ms, (unsigned long)t->runs,
                   (unsigned long)t->last_us, (unsigned long)t->max_us,
                   (unsigned long)(cpu_x10 / 10U), (unsigned long)(cpu_x10 % 10U));
    embeddedCliPrint(cli, line);
  }
}

static void execute(EmbeddedCli *cli, device_action_t action)
{
  if (!device_execute(action))
  {
    embeddedCliPrint(cli, "Unavailable or busy");
    return;
  }
  if (action == DEVICE_ADC_READ || (action >= DEVICE_PWM_ON && action <= DEVICE_PWM_TOGGLE))
  {
    print_status(cli);
  }
  else
  {
    embeddedCliPrint(cli, "OK");
  }
}

static void print_uart(EmbeddedCli *cli, unsigned port)
{
  const uart_port_info_t *pins = &uart_ports[port];
  const uart_port_status_t status = uart_debug_status(port);
  char line[112];
  (void)snprintf(line, sizeof(line), "%s %s | %lu %s | TX %s RX %s",
                 pins->name, pins->monitor ? "MON" : (status.enabled ? "ON" : "OFF"),
                 (unsigned long)status.baud, uart_formats[status.format], pins->tx_pin, pins->rx_pin);
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "RX %lu bytes | TX %lu bytes | errors %lu",
                 (unsigned long)status.rx_bytes, (unsigned long)status.tx_bytes,
                 (unsigned long)status.rx_errors);
  embeddedCliPrint(cli, line);
}

static void uart_command(EmbeddedCli *cli, const char *args, unsigned argc)
{
  if (argc == 0U)
  {
    for (unsigned i = 0; i < UART_PORT_COUNT; ++i) print_uart(cli, i);
    return;
  }

  const char *number = embeddedCliGetToken(args, 1U);
  unsigned port = UART_PORT_COUNT;
  for (unsigned i = 0; i < UART_PORT_COUNT; ++i)
  {
    if (number[0] == '0' + uart_ports[i].number && number[1] == '\0')
    {
      port = i;
      break;
    }
  }
  if (port == UART_PORT_COUNT)
  {
    embeddedCliPrint(cli, "Choose UART 1, 2, 4 or 5");
    return;
  }
  if (argc == 1U)
  {
    print_uart(cli, port);
    return;
  }
  if (uart_ports[port].monitor)
  {
    embeddedCliPrint(cli, "USART2 is the active console and is read only");
    return;
  }

  const char *operation = embeddedCliGetToken(args, 2U);
  bool ok = false;
  if (argc == 2U)
  {
    if (strcmp(operation, "on") == 0) ok = uart_debug_enable(port, true);
    if (strcmp(operation, "off") == 0) ok = uart_debug_enable(port, false);
    if (strcmp(operation, "test") == 0) ok = uart_debug_test_tx(port);
  }
  else if (argc == 3U)
  {
    const char *value = embeddedCliGetToken(args, 3U);
    const uart_port_status_t status = uart_debug_status(port);
    unsigned baud = 0;
    while (baud < UART_BAUD_COUNT && uart_bauds[baud] != status.baud) ++baud;
    if (strcmp(operation, "baud") == 0)
    {
      for (unsigned i = 0; i < UART_BAUD_COUNT; ++i)
      {
        char rate[12];
        (void)snprintf(rate, sizeof(rate), "%lu", (unsigned long)uart_bauds[i]);
        if (strcmp(rate, value) == 0)
        {
          ok = uart_debug_set_format(port, i, status.format);
          break;
        }
      }
    }
    if (strcmp(operation, "frame") == 0)
    {
      for (unsigned i = 0; i < UART_FORMAT_COUNT; ++i)
      {
        if (strcmp(uart_formats[i], value) == 0)
        {
          ok = uart_debug_set_format(port, baud, i);
          break;
        }
      }
    }
  }
  if (ok) print_uart(cli, port);
  else embeddedCliPrint(cli, "Invalid, disabled or busy. See help uart.");
}

static bool parse_percent(const char *digits, uint8_t *result)
{
  if (digits == NULL || *digits == '\0')
  {
    return false;
  }
  unsigned value = 0;
  for (const char *ch = digits; *ch != '\0'; ++ch)
  {
    if (*ch < '0' || *ch > '9')
    {
      return false;
    }
    value = value * 10U + (unsigned)(*ch - '0');
    if (value > 100U)
    {
      return false;
    }
  }
  *result = (uint8_t)value;
  return true;
}

static bool set_level(uintptr_t id, const char *key, const char *digits)
{
  uint8_t level;
  if (!parse_percent(digits, &level))
  {
    return false;
  }
  if (id == CMD_PWM && strcmp(key, "duty") == 0)
  {
    return device_set_pwm_duty(level);
  }
  if (id == CMD_BEEP && strcmp(key, "volume") == 0)
  {
    return device_set_buzzer_volume(level);
  }
  if (id == CMD_RGB && strcmp(key, "brightness") == 0)
  {
    return device_set_rgb_brightness(level);
  }
  return false;
}

static bool set_tone(const char *argument)
{
  static const char *const names[] = {"low", "mid", "high"};
  for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
  {
    if (strcmp(argument, names[i]) == 0)
    {
      return device_set_buzzer_tone(i);
    }
  }
  return false;
}

static void print_identity(EmbeddedCli *cli)
{
  const identity_info_t *id = identity_info();
  const ext_flash_info_t *fl = ext_flash_info();
  char hw_str[16];
  char line[96];
  identity_format_hw_rev(id->hw_rev, hw_str, sizeof(hw_str));

  (void)snprintf(line, sizeof(line), "PRODUCT=%s", NEKOLAB_PRODUCT_NAME);
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "FW=%s+%s", NEKOLAB_FW_VERSION, NEKOLAB_GIT_HASH);
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "SN=%s", id->sn);
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "STATE=%s", identity_state_name(id->state));
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "OTP_LOCK=%s", id->otp_hw_locked ? "LOCKED" : "UNLOCKED");
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "HW_REV=%s", hw_str);
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "BATCH=%s", id->batch);
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "MFG_DATE=%08lu", (unsigned long)id->mfg_date);
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "MCU_UID=%s", id->uid_hex);
  embeddedCliPrint(cli, line);
  (void)snprintf(line, sizeof(line), "UID_TOKEN=%s", id->uid_token);
  embeddedCliPrint(cli, line);
  if (fl->detected)
  {
    (void)snprintf(line, sizeof(line), "FLASH_UID=%02X%02X%02X%02X%02X%02X%02X%02X",
                   (unsigned)fl->uid[0], (unsigned)fl->uid[1], (unsigned)fl->uid[2], (unsigned)fl->uid[3],
                   (unsigned)fl->uid[4], (unsigned)fl->uid[5], (unsigned)fl->uid[6], (unsigned)fl->uid[7]);
    embeddedCliPrint(cli, line);
  }
}

static void id_command(EmbeddedCli *cli, char *args, unsigned argc)
{
  if (argc == 0U)
  {
    print_identity(cli);
    return;
  }
  const char *sub = embeddedCliGetToken(args, 1U);
  if (sub != NULL && strcmp(sub, "burn") == 0)
  {
    if (argc != 6U)
    {
      embeddedCliPrint(cli, "Usage: id burn <SN> <HW_REV> <BATCH> <YYYYMMDD> <UID_TOKEN>");
      return;
    }
    const char *sn = embeddedCliGetToken(args, 2U);
    const char *hw_s = embeddedCliGetToken(args, 3U);
    const char *batch = embeddedCliGetToken(args, 4U);
    const char *date_s = embeddedCliGetToken(args, 5U);
    const char *token = embeddedCliGetToken(args, 6U);
    uint16_t hw_rev = 0U;
    if (!identity_parse_hw_rev(hw_s, &hw_rev))
    {
      embeddedCliPrint(cli, "BURN_FAIL=BAD_HW_REV (expected e.g. v1.0)");
      return;
    }
    uint32_t mfg_date = 0U;
    if (date_s == NULL || strlen(date_s) != 8U)
    {
      embeddedCliPrint(cli, "BURN_FAIL=BAD_DATE (expected YYYYMMDD)");
      return;
    }
    for (unsigned i = 0U; i < 8U; ++i)
    {
      if (date_s[i] < '0' || date_s[i] > '9')
      {
        embeddedCliPrint(cli, "BURN_FAIL=BAD_DATE (expected YYYYMMDD)");
        return;
      }
      mfg_date = mfg_date * 10U + (uint32_t)(date_s[i] - '0');
    }
    uint32_t flags = IDENTITY_FLAG_MFG_PASS;
    if (strcmp(batch, "FOUNDERS") == 0) flags |= IDENTITY_FLAG_FOUNDERS;
    const identity_burn_result_t res = identity_provision_otp(sn, hw_rev, batch, (uint32_t)mfg_date, flags, token);
    char line[64];
    if (res == IDENTITY_BURN_OK)
    {
      (void)snprintf(line, sizeof(line), "BURN_OK=%s OTP_LOCK=LOCKED", identity_info()->sn);
      embeddedCliPrint(cli, line);
    }
    else
    {
      (void)snprintf(line, sizeof(line), "BURN_FAIL=%s", identity_burn_result_name(res));
      embeddedCliPrint(cli, line);
    }
    return;
  }
  embeddedCliPrint(cli, "Usage: id | id burn <SN> <HW_REV> <BATCH> <YYYYMMDD> <UID_TOKEN>");
}

static void command(EmbeddedCli *cli, char *args, void *context)
{
  const uintptr_t id = (uintptr_t)context;
  const char *arg = embeddedCliGetToken(args, 1U);
  const unsigned argc = embeddedCliGetTokenCount(args);
  if (id == CMD_ID)
  {
    id_command(cli, args, argc);
    return;
  }
  if (id == CMD_UART)
  {
    uart_command(cli, args, argc);
    return;
  }
  if (argc == 2U && (id == CMD_PWM || id == CMD_BEEP || id == CMD_RGB))
  {
    const char *value = embeddedCliGetToken(args, 2U);
    const bool ok = id == CMD_BEEP && strcmp(arg, "tone") == 0
        ? set_tone(value) : set_level(id, arg, value);
    if (ok)
    {
      print_status(cli);
    }
    else
    {
      embeddedCliPrint(cli, "Invalid setting or peripheral unavailable");
    }
    return;
  }
  if (argc > 1U)
  {
    embeddedCliPrint(cli, "Too many arguments");
    return;
  }
  switch (id)
  {
    case CMD_STATUS:
      if (arg == NULL) { print_status(cli); return; }
      break;
    case CMD_UI:
      if (arg != NULL)
      {
        static const char *const directions[] = { "prev", "next", "enter", "back", "home" };
        for (unsigned i = 0; i < sizeof(directions) / sizeof(directions[0]); ++i)
        {
          if (strcmp(arg, directions[i]) == 0)
          {
            (void)ui_post_event((ui_event_t)i);
            embeddedCliPrint(cli, "OK");
            return;
          }
        }
      }
      break;
    case CMD_TOP:
      if (arg == NULL || strcmp(arg, "reset") == 0)
      {
        print_top(cli, arg != NULL);
        return;
      }
      break;
    case CMD_ADC:
      if (arg == NULL || strcmp(arg, "read") == 0) { execute(cli, DEVICE_ADC_READ); return; }
      break;
    case CMD_PWM:
      if (arg != NULL && strcmp(arg, "on") == 0) { execute(cli, DEVICE_PWM_ON); return; }
      if (arg != NULL && strcmp(arg, "off") == 0) { execute(cli, DEVICE_PWM_OFF); return; }
      break;
    case CMD_LOG:
      if (arg != NULL && strcmp(arg, "tail") == 0) { print_events(cli); return; }
      break;
    case CMD_BEEP:
      if (arg == NULL) { execute(cli, DEVICE_BEEP); return; }
      break;
    case CMD_RGB:
      if (arg == NULL) { execute(cli, DEVICE_RGB_NEXT); return; }
      break;
    case CMD_FLASH:
      if (arg == NULL) { print_flash(cli); return; }
      if (strcmp(arg, "test") == 0)
      {
        if (device_execute(DEVICE_FLASH_STATUS))
          embeddedCliPrint(cli, "SPI Flash self-test started (4KB erase + 256B R/W). Run 'flash' to check.");
        else
          embeddedCliPrint(cli, "SPI Flash unavailable or busy.");
        return;
      }
      if (strcmp(arg, "upload") == 0)
      {
        if (!ext_flash_info()->detected || ext_flash_busy())
        {
          embeddedCliPrint(cli, "SPI Flash unavailable or busy.");
          return;
        }
        upload_active = true;
        upload_state = 0U;
        upload_pos = 0U;
        upload_last_rx_at = HAL_GetTick();
        const char ready_msg[] = "\r\nREADY\r\n";
        for (size_t i = 0; i < sizeof(ready_msg) - 1U; ++i)
          uart_send_raw_byte((uint8_t)ready_msg[i]);
        return;
      }
      break;
    case CMD_PATTERN: execute(cli, DEVICE_TFT_PATTERN); return;
    case CMD_PWM_TOGGLE: execute(cli, DEVICE_PWM_TOGGLE); return;
    case CMD_TFT:
      if (arg != NULL && strcmp(arg, "pattern") == 0) { execute(cli, DEVICE_TFT_PATTERN); return; }
      break;
    default: break;
  }
  embeddedCliPrint(cli, "Invalid argument. See help.");
}

#define COMMAND(name, help, id) { name, help, true, (void *)(uintptr_t)(id), command }
static const CliCommandBinding bindings[] = {
  COMMAND("status", "Print device status", CMD_STATUS),
  COMMAND("id", "id | id burn <SN> <HW> <BATCH> <DATE> <TOKEN> - OTP traceability", CMD_ID),
  COMMAND("adc", "adc read - refresh PA2 sample", CMD_ADC),
  COMMAND("pwm", "pwm on|off | pwm duty 0..100", CMD_PWM),
  COMMAND("log", "log tail - show recent events", CMD_LOG),
  COMMAND("beep", "beep | beep tone low|mid|high | beep volume 0..100", CMD_BEEP),
  COMMAND("rgb", "rgb | rgb brightness 0..100", CMD_RGB),
  COMMAND("tft", "tft pattern - show TFT color pattern", CMD_TFT),
  COMMAND("flash", "flash [test|upload] - inspect SPI2 Flash, R/W test, or upload font", CMD_FLASH),
  COMMAND("ui", "ui prev|next|enter|back|home - navigate the screen", CMD_UI),
  COMMAND("uart", "uart [1|2|4|5] [on|off|test|baud <rate>|frame <8N1|8E1|8O1|8N2>]", CMD_UART),
  COMMAND("top", "top [reset] - show task execution times and CPU%", CMD_TOP),
  COMMAND("a", "Alias for adc read", CMD_ADC),
  COMMAND("b", "Alias for beep", CMD_BEEP),
  COMMAND("r", "Alias for rgb", CMD_RGB),
  COMMAND("p", "Toggle PWM", CMD_PWM_TOGGLE),
  COMMAND("t", "Alias for tft pattern", CMD_PATTERN),
  COMMAND("f", "Alias for flash", CMD_FLASH),
};
#undef COMMAND

static bool configure_cli(void)
{
  EmbeddedCliConfig config = *embeddedCliDefaultConfig();
  config.invitation = "neko> ";
  config.rxBufferSize = 32;
  config.cmdBufferSize = 80;
  config.historyBufferSize = 96;
  config.maxBindingCount = sizeof(bindings) / sizeof(bindings[0]);
  config.cliBuffer = cli_storage;
  config.cliBufferSize = sizeof(cli_storage);
  terminal = embeddedCliNew(&config);
  if (terminal == NULL)
  {
    return false;
  }
  terminal->writeChar = uart_output;
  for (unsigned i = 0; i < sizeof(bindings) / sizeof(bindings[0]); ++i)
  {
    if (!embeddedCliAddBinding(terminal, bindings[i]))
    {
      terminal = NULL;
      return false;
    }
  }
  return true;
}

bool console_init(void)
{
  if (!configure_cli())
  {
    return false;
  }
  // The generated HAL setup configures USART2. This interrupt-driven port owns UE.
  LL_USART_Enable(USART2);
  const uint32_t started_at = HAL_GetTick();
  while (LL_USART_IsActiveFlag_TEACK(USART2) == 0U || LL_USART_IsActiveFlag_REACK(USART2) == 0U)
  {
    if (HAL_GetTick() - started_at >= 20U)
    {
      LL_USART_Disable(USART2);
      terminal = NULL;
      return false;
    }
  }
  HAL_CORTEX_NVIC_EnableIRQ(USART2_IRQn);
  LL_USART_EnableIT_RXNE_RXFNE(USART2);
  char banner[96];
  (void)snprintf(banner, sizeof(banner), "%s %s+%s | SN:%s | 115200 8N1",
                 NEKOLAB_PRODUCT_NAME, NEKOLAB_FW_VERSION, NEKOLAB_GIT_HASH, identity_info()->sn);
  console_report(banner);
  return true;
}

bool console_busy(void)
{
  return upload_active || rx_read != rx_write || tx_read != tx_write;
}

void console_poll(void)
{
  if (terminal == NULL)
  {
    return;
  }
  if (handled_errors != rx_errors)
  {
    const uint32_t irq_state = __get_PRIMASK();
    __disable_irq();
    rx_read = rx_write;
    const uint32_t errors = rx_errors;
    __set_PRIMASK(irq_state);
    device_record(DEVICE_UART_ERROR, false, (int)(errors - handled_errors));
    handled_errors = errors;
    discard_line = true;
    if (!configure_cli())
    {
      return;
    }
    console_report("UART RX overrun. Press Enter, then retry the command.");
  }
  if (upload_active)
  {
    const uint32_t now = HAL_GetTick();
    if (now - upload_last_rx_at >= UPLOAD_TIMEOUT_MS)
    {
      upload_active = false;
      upload_state = 0U;
      console_report("Flash upload timed out.");
    }
    while (rx_read != rx_write && upload_active)
    {
      __DMB();
      const uint8_t ch = rx_buffer[rx_read];
      rx_read = (rx_read + 1U) % RX_SIZE;
      upload_feed_byte(ch, now);
    }
    while (tx_read != tx_write && LL_USART_IsActiveFlag_TXE_TXFNF(USART2) != 0U)
    {
      LL_USART_TransmitData8(USART2, tx_buffer[tx_read]);
      ++transmitted_total;
      tx_read = (tx_read + 1U) % TX_SIZE;
    }
    return;
  }
  for (unsigned i = 0; i < POLL_BUDGET && rx_read != rx_write &&
       handled_errors == rx_errors && (tx_write + TX_SIZE - tx_read) % TX_SIZE < TX_SIZE - 1024U; ++i)
  {
    __DMB();
    const char ch = (char)rx_buffer[rx_read];
    rx_read = (rx_read + 1U) % RX_SIZE;
    if (discard_line)
    {
      discard_line = ch != '\r' && ch != '\n';
      continue;
    }
    embeddedCliReceiveChar(terminal, ch);
    embeddedCliProcess(terminal);
    if (upload_active) break;
  }
  while (tx_read != tx_write && LL_USART_IsActiveFlag_TXE_TXFNF(USART2) != 0U)
  {
    LL_USART_TransmitData8(USART2, tx_buffer[tx_read]);
    ++transmitted_total;
    tx_read = (tx_read + 1U) % TX_SIZE;
  }
}
