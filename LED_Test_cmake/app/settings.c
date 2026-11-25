#include "settings.h"
#include "stm32c5xx.h"
#include "stm32c5xx_hal.h"
#include "stm32c5xx_hal_flash_itf.h"
#include "stm32c5xx_ll_flash.h"

#include <string.h>

/*
 * Persistent settings stored in the final 8 KiB page of Bank 2 (Page 15):
 *   0x0803E000 .. 0x0803FFFF
 * Reserved out of ROM in stm32c542xc_flash.ld so firmware growth and Bank 1
 * reflashing never touch user parameters.
 *
 * Uses 32-byte (2 x 128-bit quad-word) append-only slots (256 slots per erase
 * cycle) with magic, version, sequence counter, and CRC32 integrity check.
 */
enum {
  SETTINGS_FLASH_ADDR = 0x0803E000UL,
  SETTINGS_PAGE_SIZE  = 0x2000U,
  SETTINGS_BANK       = LL_FLASH_ERASE_BANK_2,
  SETTINGS_PAGE_INDEX = 15U,
  SETTINGS_MAGIC      = 0x43355354UL, /* "C5ST" */
  SETTINGS_VERSION    = 1U,
  SETTINGS_TIMEOUT_MS = 100U,
};

typedef struct __attribute__((aligned(4)))
{
  uint32_t magic;
  uint16_t version;
  uint16_t seq;
  uint32_t pwm_freq_hz;
  uint16_t buzzer_custom_hz;
  uint8_t pwm_on;
  uint8_t pwm_duty;
  uint8_t buzzer_tone;
  uint8_t buzzer_note;
  uint8_t buzzer_volume;
  uint8_t boot_sound;
  uint8_t rgb_index;
  uint8_t rgb_brightness;
  uint8_t uart_packed[3];
  uint8_t reserved[3];
  uint32_t crc32;
} settings_record_t;

_Static_assert(sizeof(settings_record_t) == 32U, "settings_record_t must be 2 quad-words (32 bytes)");

enum {
  SETTINGS_SLOT_COUNT = SETTINGS_PAGE_SIZE / sizeof(settings_record_t),
};

static uint16_t latest_seq;
static int latest_slot = -1;

static uint32_t calc_crc32(const void *data, size_t len)
{
  const uint8_t *p = (const uint8_t *)data;
  uint32_t crc = 0xFFFFFFFFUL;
  for (size_t i = 0; i < len; ++i)
  {
    crc ^= p[i];
    for (unsigned b = 0; b < 8U; ++b)
      crc = (crc >> 1U) ^ (0xEDB88320UL & (uint32_t)-(int32_t)(crc & 1U));
  }
  return ~crc;
}

static bool slot_is_erased(unsigned slot)
{
  const volatile uint32_t *w = (const volatile uint32_t *)(SETTINGS_FLASH_ADDR + slot * sizeof(settings_record_t));
  for (unsigned i = 0; i < sizeof(settings_record_t) / 4U; ++i)
    if (w[i] != 0xFFFFFFFFUL) return false;
  return true;
}

static void read_slot(unsigned slot, settings_record_t *rec)
{
  const volatile uint32_t *src = (const volatile uint32_t *)(SETTINGS_FLASH_ADDR + slot * sizeof(settings_record_t));
  uint32_t *dst = (uint32_t *)rec;
  for (unsigned i = 0; i < sizeof(settings_record_t) / 4U; ++i)
    dst[i] = src[i];
}

static bool record_valid(const settings_record_t *rec)
{
  if (rec->magic != SETTINGS_MAGIC || rec->version != SETTINGS_VERSION) return false;
  return rec->crc32 == calc_crc32(rec, sizeof(settings_record_t) - sizeof(uint32_t));
}

static void pack_record(const app_settings_t *in, uint16_t seq, settings_record_t *rec)
{
  memset(rec, 0, sizeof(*rec));
  rec->magic = SETTINGS_MAGIC;
  rec->version = SETTINGS_VERSION;
  rec->seq = seq;
  rec->pwm_freq_hz = in->pwm_freq_hz;
  rec->buzzer_custom_hz = in->buzzer_custom_hz;
  rec->pwm_on = in->pwm_on;
  rec->pwm_duty = in->pwm_duty;
  rec->buzzer_tone = in->buzzer_tone;
  rec->buzzer_note = in->buzzer_note;
  rec->buzzer_volume = in->buzzer_volume;
  rec->boot_sound = in->boot_sound;
  rec->rgb_index = in->rgb_index;
  rec->rgb_brightness = in->rgb_brightness;
  memcpy(rec->uart_packed, in->uart_packed, sizeof(rec->uart_packed));
  rec->crc32 = calc_crc32(rec, sizeof(settings_record_t) - sizeof(uint32_t));
}

static void unpack_record(const settings_record_t *rec, app_settings_t *out)
{
  out->pwm_freq_hz = rec->pwm_freq_hz;
  out->buzzer_custom_hz = rec->buzzer_custom_hz;
  out->pwm_on = rec->pwm_on;
  out->pwm_duty = rec->pwm_duty;
  out->buzzer_tone = rec->buzzer_tone;
  out->buzzer_note = rec->buzzer_note;
  out->buzzer_volume = rec->buzzer_volume;
  out->boot_sound = rec->boot_sound;
  out->rgb_index = rec->rgb_index;
  out->rgb_brightness = rec->rgb_brightness;
  memcpy(out->uart_packed, rec->uart_packed, sizeof(out->uart_packed));
}

static bool flash_wait_done(void)
{
  const uint32_t start = HAL_GetTick();
  while (LL_FLASH_IsActiveFlag(FLASH, LL_FLASH_FLAG_STATUS_ALL) != 0U)
  {
    if (HAL_GetTick() - start > SETTINGS_TIMEOUT_MS) return false;
  }
  const uint32_t err = LL_FLASH_ReadFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL);
  if (err != 0U)
  {
    LL_FLASH_ClearFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL);
    return false;
  }
  if (LL_FLASH_IsActiveFlag_EOP(FLASH) != 0U)
    LL_FLASH_ClearFlag_EOP(FLASH);
  return true;
}

static bool erase_settings_page(void)
{
  if (HAL_FLASH_ITF_Unlock(HAL_FLASH) != HAL_OK) return false;
  LL_FLASH_ClearFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL | LL_FLASH_FLAG_EOP);

  bool ok = flash_wait_done();
  if (ok)
  {
    LL_FLASH_StartErasePage(FLASH, SETTINGS_BANK, LL_FLASH_ERASE_USER_AREA, SETTINGS_PAGE_INDEX);
    __DSB();
    ok = flash_wait_done();
    LL_FLASH_DisablePageErase(FLASH);
  }
  (void)HAL_FLASH_ITF_Lock(HAL_FLASH);
  if (ok) latest_slot = -1;
  return ok;
}

static bool program_slot(unsigned slot, const settings_record_t *rec)
{
  if (HAL_FLASH_ITF_Unlock(HAL_FLASH) != HAL_OK) return false;
  LL_FLASH_ClearFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL | LL_FLASH_FLAG_EOP);

  bool ok = flash_wait_done();
  if (ok)
  {
    const uint32_t *src = (const uint32_t *)rec;
    uint32_t addr = SETTINGS_FLASH_ADDR + slot * sizeof(settings_record_t);
    LL_FLASH_EnableProgramming(FLASH);
    for (unsigned qw = 0; qw < sizeof(settings_record_t) / 16U && ok; ++qw)
    {
      volatile uint32_t *dst = (volatile uint32_t *)(addr + qw * 16U);
      const uint32_t primask = __get_PRIMASK();
      __disable_irq();
      dst[0] = src[qw * 4U + 0U];
      dst[1] = src[qw * 4U + 1U];
      dst[2] = src[qw * 4U + 2U];
      dst[3] = src[qw * 4U + 3U];
      __DSB();
      __set_PRIMASK(primask);
      ok = flash_wait_done();
    }
    LL_FLASH_DisableProgramming(FLASH);
  }
  (void)HAL_FLASH_ITF_Lock(HAL_FLASH);

  if (!ok) return false;
  settings_record_t verify;
  read_slot(slot, &verify);
  return memcmp(&verify, rec, sizeof(verify)) == 0;
}

bool settings_load(app_settings_t *out)
{
  settings_record_t rec;
  latest_slot = -1;
  latest_seq = 0U;

  for (unsigned slot = 0; slot < SETTINGS_SLOT_COUNT; ++slot)
  {
    if (slot_is_erased(slot)) break;
    read_slot(slot, &rec);
    if (record_valid(&rec))
    {
      latest_slot = (int)slot;
      latest_seq = rec.seq;
    }
  }

  if (latest_slot < 0) return false;
  read_slot((unsigned)latest_slot, &rec);
  unpack_record(&rec, out);
  return true;
}

bool settings_save(const app_settings_t *in)
{
  /* Skip writing if identical to the latest stored record. */
  if (latest_slot >= 0)
  {
    settings_record_t existing;
    read_slot((unsigned)latest_slot, &existing);
    if (record_valid(&existing))
    {
      app_settings_t cur;
      unpack_record(&existing, &cur);
      if (memcmp(&cur, in, sizeof(cur)) == 0) return true;
    }
  }

  /* Find first erased slot. */
  int target = -1;
  for (unsigned slot = (latest_slot >= 0 ? (unsigned)(latest_slot + 1) : 0U); slot < SETTINGS_SLOT_COUNT; ++slot)
  {
    if (slot_is_erased(slot))
    {
      target = (int)slot;
      break;
    }
  }

  if (target < 0)
  {
    if (!erase_settings_page()) return false;
    target = 0;
  }

  uint16_t next_seq = (uint16_t)(latest_seq + 1U);
  if (next_seq == 0U) next_seq = 1U;

  settings_record_t rec;
  pack_record(in, next_seq, &rec);
  if (!program_slot((unsigned)target, &rec)) return false;

  latest_slot = target;
  latest_seq = next_seq;
  return true;
}

bool settings_erase(void)
{
  latest_seq = 0U;
  return erase_settings_page();
}

uint16_t settings_save_count(void)
{
  return latest_seq;
}
