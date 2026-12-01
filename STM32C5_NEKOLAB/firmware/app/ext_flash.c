#include "ext_flash.h"
#include "main.h"

#include <string.h>

/*
 * External SPI2 NOR Flash driver for PY25Q128HA-WXH-IR (16 MiB, JEDEC 85 20 18)
 * and standard 25Q-series SPI NOR chips.
 *
 * Bus: SPI2 (PB10 SCK, PA7 MISO, PB2 MOSI), CS = PB1 (SPI2_CS_PIN, active low).
 * Self-test uses a non-blocking state machine on the final 4 KiB scratch sector
 * (capacity - 0x1000) so it never stalls the cooperative scheduler or touches
 * asset storage at the start of Flash.
 */
enum
{
  CMD_WRITE_ENABLE  = 0x06U,
  CMD_READ_SR1      = 0x05U,
  CMD_READ_DATA     = 0x03U,
  CMD_FAST_READ     = 0x0BU,
  CMD_PAGE_PROGRAM  = 0x02U,
  CMD_SECTOR_ERASE  = 0x20U,
  CMD_READ_UID      = 0x4BU,
  CMD_READ_JEDEC_ID = 0x9FU,
  CMD_RELEASE_PD    = 0xABU,

  SR1_WIP_MASK      = 0x01U,
  SPI_TIMEOUT_MS    = 20U,
  ERASE_TIMEOUT_MS  = 500U,
  PROG_TIMEOUT_MS   = 50U,
  SECTOR_SIZE       = 4096U,
  PAGE_SIZE         = 256U,
};

typedef enum
{
  PHASE_IDLE = 0,
  PHASE_ERASE_WAIT,
  PHASE_PROG_WAIT,
} test_phase_t;

static ext_flash_info_t info;
static test_phase_t phase = PHASE_IDLE;
static uint32_t test_addr;
static uint32_t test_started_at;
static uint32_t step_started_at;
static uint8_t test_seq;
static uint8_t expected_page[PAGE_SIZE];

static void cs_low(void)
{
  HAL_GPIO_WritePin(SPI2_CS_PORT, SPI2_CS_PIN, SPI2_CS_ACTIVE_STATE);
}

static void cs_high(void)
{
  HAL_GPIO_WritePin(SPI2_CS_PORT, SPI2_CS_PIN, SPI2_CS_INACTIVE_STATE);
}

static bool spi_tx(const uint8_t *tx, size_t len)
{
  return HAL_SPI_Transmit(mx_spi2_gethandle(), tx, (uint32_t)len, SPI_TIMEOUT_MS) == HAL_OK;
}

static bool spi_rx(uint8_t *rx, size_t len)
{
  /* Use TX-paced full-duplex transfers so SCK never outruns the CPU FIFO (zero OVR at any speed). */
  static const uint8_t dummy[32] = { 0U };
  size_t off = 0U;
  while (off < len)
  {
    const size_t chunk = (len - off > sizeof(dummy)) ? sizeof(dummy) : (len - off);
    if (HAL_SPI_TransmitReceive(mx_spi2_gethandle(), dummy, rx + off,
                                (uint32_t)chunk, SPI_TIMEOUT_MS) != HAL_OK)
      return false;
    off += chunk;
  }
  return true;
}

static bool spi_txrx(const uint8_t *tx, uint8_t *rx, size_t len)
{
  return HAL_SPI_TransmitReceive(mx_spi2_gethandle(), tx, rx, (uint32_t)len, SPI_TIMEOUT_MS) == HAL_OK;
}

static bool read_sr1(uint8_t *sr1)
{
  const uint8_t tx[2] = { CMD_READ_SR1, 0x00U };
  uint8_t rx[2] = { 0U, 0U };
  cs_low();
  const bool ok = spi_txrx(tx, rx, sizeof(tx));
  cs_high();
  if (ok) *sr1 = rx[1];
  return ok;
}

static bool write_enable(void)
{
  const uint8_t cmd = CMD_WRITE_ENABLE;
  cs_low();
  const bool ok = spi_tx(&cmd, 1U);
  cs_high();
  return ok;
}

static const char *identify_model(const uint8_t jedec[3])
{
  if (jedec[0] == 0x85U && (jedec[1] == 0x20U || jedec[1] == 0x60U))
  {
    if (jedec[2] == 0x18U) return "PY25Q128HA";
    if (jedec[2] == 0x17U) return "PY25Q64HA";
    if (jedec[2] == 0x16U) return "PY25Q32HA";
    return "PY25Qxx";
  }
  if (jedec[0] == 0xC8U && jedec[1] == 0x40U && jedec[2] == 0x18U) return "GD25Q128E";
  if (jedec[0] == 0xEFU && jedec[1] == 0x40U && jedec[2] == 0x18U) return "W25Q128";
  if (jedec[0] == 0xC2U && jedec[1] == 0x20U && jedec[2] == 0x18U) return "MX25L128";
  return "SPI NOR";
}

static bool read_raw(uint32_t addr, uint8_t *buf, size_t len)
{
  const uint8_t hdr[5] = {
    CMD_FAST_READ,
    (uint8_t)(addr >> 16U),
    (uint8_t)(addr >> 8U),
    (uint8_t)addr,
    0x00U, /* Fast Read dummy byte (supports up to 104+ MHz on PY25Q128HA) */
  };
  cs_low();
  bool ok = spi_tx(hdr, sizeof(hdr));
  if (ok) ok = spi_rx(buf, len);
  cs_high();
  return ok;
}

bool ext_flash_read(uint32_t addr, uint8_t *buf, size_t len)
{
  if (!info.detected || buf == NULL || len == 0U || phase != PHASE_IDLE) return false;
  if (addr >= info.capacity_bytes || len > info.capacity_bytes - addr) return false;
  return read_raw(addr, buf, len);
}

static bool wait_wip_clear(uint32_t timeout_ms)
{
  const uint32_t start = HAL_GetTick();
  uint8_t sr1 = SR1_WIP_MASK;
  while (HAL_GetTick() - start <= timeout_ms)
  {
    if (!read_sr1(&sr1)) return false;
    if ((sr1 & SR1_WIP_MASK) == 0U) return true;
  }
  return false;
}

bool ext_flash_erase_sector_sync(uint32_t addr)
{
  if (!info.detected || phase != PHASE_IDLE) return false;
  if ((addr & (SECTOR_SIZE - 1U)) != 0U || addr >= info.capacity_bytes) return false;
  if (!wait_wip_clear(ERASE_TIMEOUT_MS) || !write_enable()) return false;

  const uint8_t cmd[4] = {
    CMD_SECTOR_ERASE,
    (uint8_t)(addr >> 16U),
    (uint8_t)(addr >> 8U),
    (uint8_t)addr,
  };
  cs_low();
  const bool ok = spi_tx(cmd, sizeof(cmd));
  cs_high();
  return ok && wait_wip_clear(ERASE_TIMEOUT_MS);
}

bool ext_flash_write_page_sync(uint32_t addr, const uint8_t *data, size_t len)
{
  if (!info.detected || phase != PHASE_IDLE || data == NULL || len == 0U || len > PAGE_SIZE) return false;
  if (addr >= info.capacity_bytes || len > info.capacity_bytes - addr) return false;
  if ((addr & (PAGE_SIZE - 1U)) + len > PAGE_SIZE) return false;
  if (!wait_wip_clear(PROG_TIMEOUT_MS) || !write_enable()) return false;

  const uint8_t hdr[4] = {
    CMD_PAGE_PROGRAM,
    (uint8_t)(addr >> 16U),
    (uint8_t)(addr >> 8U),
    (uint8_t)addr,
  };
  cs_low();
  const bool ok = spi_tx(hdr, sizeof(hdr)) && spi_tx(data, len);
  cs_high();
  return ok && wait_wip_clear(PROG_TIMEOUT_MS);
}

bool ext_flash_init(void)
{
  memset(&info, 0, sizeof(info));
  phase = PHASE_IDLE;
  info.model_name = "Not Found";
  info.test_state = EXT_FLASH_TEST_IDLE;
  info.test_detail = "Idle";

  /* Ensure both SPI2 chip selects are deasserted before probing. */
  HAL_GPIO_WritePin(SPI2_CS2_PORT, SPI2_CS2_PIN, SPI2_CS2_INACTIVE_STATE);
  cs_high();

  /* Wake chip if it was left in Deep Power-Down. */
  const uint8_t wake = CMD_RELEASE_PD;
  cs_low();
  (void)spi_tx(&wake, 1U);
  cs_high();

  /* Read JEDEC ID (9Fh) */
  const uint8_t id_tx[4] = { CMD_READ_JEDEC_ID, 0U, 0U, 0U };
  uint8_t id_rx[4] = { 0U };
  cs_low();
  const bool id_ok = spi_txrx(id_tx, id_rx, sizeof(id_tx));
  cs_high();

  if (!id_ok) return false;
  info.jedec[0] = id_rx[1];
  info.jedec[1] = id_rx[2];
  info.jedec[2] = id_rx[3];

  /* Reject all-0x00 / all-0xFF floating MISO lines and implausible capacity codes. */
  if (info.jedec[0] == 0x00U || info.jedec[0] == 0xFFU
      || info.jedec[2] < 0x10U || info.jedec[2] > 0x1BU)
  {
    return false;
  }

  info.detected = true;
  info.capacity_bytes = 1UL << info.jedec[2];
  info.model_name = identify_model(info.jedec);

  /* Read 64-bit Unique ID (4Bh + 4 dummy bytes + 8 UID bytes) */
  const uint8_t uid_hdr[5] = { CMD_READ_UID, 0U, 0U, 0U, 0U };
  cs_low();
  if (spi_tx(uid_hdr, sizeof(uid_hdr)))
  {
    (void)spi_rx(info.uid, sizeof(info.uid));
  }
  cs_high();

  /* Enable hardware RX auto-suspend (MASRX) so polling RX never hits OVR,
   * then bump SPI2 from 9 MHz (PCLK1/16) to 18 MHz (PCLK1/8): 27.7 ns half-cycle
   * gives wide MISO setup margin while reading a 32-byte glyph in ~16 us. */
  (void)HAL_SPI_MASTER_EnableReceiverAutoSuspend(mx_spi2_gethandle());
  (void)HAL_SPI_SetBaudRatePrescaler(mx_spi2_gethandle(), HAL_SPI_BAUD_RATE_PRESCALER_8);

  return true;
}

const ext_flash_info_t *ext_flash_info(void)
{
  return &info;
}

bool ext_flash_busy(void)
{
  return phase != PHASE_IDLE;
}

static void finish_selftest(bool ok, const char *detail, uint32_t now)
{
  phase = PHASE_IDLE;
  info.test_elapsed_ms = ((int32_t)(now - test_started_at) >= 0) ? (now - test_started_at) : 0U;
  info.test_state = ok ? EXT_FLASH_TEST_PASS : EXT_FLASH_TEST_FAIL;
  info.test_detail = detail;
}

bool ext_flash_start_selftest(void)
{
  if (!info.detected || phase != PHASE_IDLE || info.capacity_bytes < SECTOR_SIZE) return false;

  uint8_t sr1 = 0U;
  if (!read_sr1(&sr1) || (sr1 & SR1_WIP_MASK) != 0U) return false;

  test_addr = info.capacity_bytes - SECTOR_SIZE;
  ++test_seq;
  for (unsigned i = 0; i < PAGE_SIZE; ++i)
  {
    expected_page[i] = (uint8_t)(0xA5U ^ i ^ (test_seq * 17U));
  }

  if (!write_enable()) return false;
  const uint8_t erase_cmd[4] = {
    CMD_SECTOR_ERASE,
    (uint8_t)(test_addr >> 16U),
    (uint8_t)(test_addr >> 8U),
    (uint8_t)test_addr,
  };
  cs_low();
  const bool ok = spi_tx(erase_cmd, sizeof(erase_cmd));
  cs_high();
  if (!ok) return false;

  test_started_at = HAL_GetTick();
  step_started_at = test_started_at;
  info.test_state = EXT_FLASH_TEST_RUNNING;
  info.test_detail = "Erasing 4KB...";
  phase = PHASE_ERASE_WAIT;
  return true;
}

void ext_flash_poll(uint32_t now)
{
  if (phase == PHASE_IDLE) return;

  uint8_t sr1 = 0U;
  if (!read_sr1(&sr1))
  {
    finish_selftest(false, "SPI SR1 err", now);
    return;
  }
  if ((sr1 & SR1_WIP_MASK) != 0U)
  {
    const uint32_t limit = (phase == PHASE_ERASE_WAIT) ? ERASE_TIMEOUT_MS : PROG_TIMEOUT_MS;
    if ((int32_t)(now - step_started_at) > (int32_t)limit)
    {
      finish_selftest(false, (phase == PHASE_ERASE_WAIT) ? "Erase timeout" : "Prog timeout", now);
    }
    return;
  }

  if (phase == PHASE_ERASE_WAIT)
  {
    /* Verify erased page reads all 0xFF before programming. */
    uint8_t verify[PAGE_SIZE];
    bool ok = read_raw(test_addr, verify, sizeof(verify));
    if (!ok)
    {
      finish_selftest(false, "Erase read err", now);
      return;
    }
    for (unsigned i = 0; i < PAGE_SIZE; ++i)
    {
      if (verify[i] != 0xFFU)
      {
        finish_selftest(false, "Erase verify fail", now);
        return;
      }
    }

    /* Program 256-byte test pattern */
    if (!write_enable())
    {
      finish_selftest(false, "WREN fail", now);
      return;
    }
    const uint8_t prog_hdr[4] = {
      CMD_PAGE_PROGRAM,
      (uint8_t)(test_addr >> 16U),
      (uint8_t)(test_addr >> 8U),
      (uint8_t)test_addr,
    };
    cs_low();
    ok = spi_tx(prog_hdr, sizeof(prog_hdr)) && spi_tx(expected_page, sizeof(expected_page));
    cs_high();
    if (!ok)
    {
      finish_selftest(false, "Prog SPI err", now);
      return;
    }

    step_started_at = now;
    info.test_detail = "Writing 256B...";
    phase = PHASE_PROG_WAIT;
    return;
  }

  if (phase == PHASE_PROG_WAIT)
  {
    uint8_t verify[PAGE_SIZE];
    const bool ok = read_raw(test_addr, verify, sizeof(verify));
    if (!ok)
    {
      finish_selftest(false, "Verify read err", now);
      return;
    }
    if (memcmp(verify, expected_page, sizeof(expected_page)) != 0)
    {
      finish_selftest(false, "Data mismatch", now);
      return;
    }
    finish_selftest(true, "R/W Verify OK", now);
  }
}
