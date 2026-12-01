#include "identity.h"

#include <stdio.h>
#include <string.h>

#ifndef HOST_IDENTITY_TEST
#include "settings.h"
#include "stm32c5xx.h"
#include "stm32c5xx_hal.h"
#include "stm32c5xx_hal_flash_itf.h"
#include "stm32c5xx_ll_flash.h"
#endif

_Static_assert(sizeof(nekolab_otp_record_t) == 64U, "nekolab_otp_record_t must be 64 bytes (fits inside 192B OTP Block 0)");

enum
{
  IDENTITY_MAGIC      = 0x4E4B4C42UL, /* "NKLB" */
  IDENTITY_SCHEMA_VER = 1U,
  OTP_TIMEOUT_MS      = 100U,
};

static identity_info_t g_id;

static uint32_t id_crc32(const void *data, size_t len)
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

static bool valid_token_str(const char *s, size_t min_len, size_t max_len)
{
  if (s == NULL) return false;
  const size_t n = strlen(s);
  if (n < min_len || n > max_len) return false;
  for (size_t i = 0; i < n; ++i)
  {
    const unsigned char c = (unsigned char)s[i];
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
                    || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
    if (!ok) return false;
  }
  return true;
}

static bool valid_mfg_date(uint32_t yyyymmdd)
{
  const uint32_t y = yyyymmdd / 10000U;
  const uint32_t m = (yyyymmdd / 100U) % 100U;
  const uint32_t d = yyyymmdd % 100U;
  return (y >= 2024U && y <= 2099U) && (m >= 1U && m <= 12U) && (d >= 1U && d <= 31U);
}

bool identity_parse_hw_rev(const char *str, uint16_t *out_rev)
{
  if (str == NULL || out_rev == NULL) return false;
  if (str[0] == 'v' || str[0] == 'V') ++str;
  unsigned maj = 0U, min = 0U;
  unsigned digits = 0U;
  while (*str >= '0' && *str <= '9')
  {
    maj = maj * 10U + (unsigned)(*str - '0');
    ++str;
    if (++digits > 2U) return false;
  }
  if (digits == 0U || *str != '.') return false;
  ++str;
  digits = 0U;
  while (*str >= '0' && *str <= '9')
  {
    min = min * 10U + (unsigned)(*str - '0');
    ++str;
    if (++digits > 2U) return false;
  }
  if (digits == 0U || *str != '\0') return false;
  *out_rev = (uint16_t)((maj << 8U) | min);
  return true;
}

void identity_format_hw_rev(uint16_t rev, char *buf, uint32_t size)
{
  snprintf(buf, size, "v%u.%u", (unsigned)(rev >> 8U), (unsigned)(rev & 0xFFU));
}

void identity_build_record(nekolab_otp_record_t *out,
                           const uint32_t mcu_uid[3],
                           const char *sn,
                           uint16_t hw_rev,
                           const char *batch,
                           uint32_t mfg_date,
                           uint32_t flags)
{
  memset(out, 0, sizeof(*out));
  out->magic = IDENTITY_MAGIC;
  out->schema_ver = IDENTITY_SCHEMA_VER;
  out->hw_rev = hw_rev;
  strncpy(out->sn, sn, sizeof(out->sn) - 1U);
  strncpy(out->batch, batch, sizeof(out->batch) - 1U);
  out->mfg_date = mfg_date;
  out->uid_hash = id_crc32(mcu_uid, sizeof(uint32_t) * 3U);
  out->flags = flags;
  out->reserved[0] = 0xFFFFFFFFUL;
  out->reserved[1] = 0xFFFFFFFFUL;
  out->crc32 = id_crc32(out, sizeof(*out) - sizeof(out->crc32));
}

identity_state_t identity_validate_record(const nekolab_otp_record_t *rec,
                                          const uint32_t mcu_uid[3],
                                          bool *out_blank)
{
  const uint8_t *raw = (const uint8_t *)rec;
  bool blank = true;
  for (size_t i = 0; i < sizeof(*rec); ++i)
  {
    if (raw[i] != 0xFFU)
    {
      blank = false;
      break;
    }
  }
  if (out_blank != NULL) *out_blank = blank;
  if (blank) return IDENTITY_UNPROVISIONED;

  if (rec->magic != IDENTITY_MAGIC || rec->schema_ver != IDENTITY_SCHEMA_VER)
    return IDENTITY_CORRUPT;

  const uint32_t expect_crc = id_crc32(rec, sizeof(*rec) - sizeof(rec->crc32));
  if (rec->crc32 != expect_crc)
    return IDENTITY_CORRUPT;

  if (rec->sn[sizeof(rec->sn) - 1U] != '\0' || rec->batch[sizeof(rec->batch) - 1U] != '\0')
    return IDENTITY_CORRUPT;

  const uint32_t expect_uid_hash = id_crc32(mcu_uid, sizeof(uint32_t) * 3U);
  if (rec->uid_hash != expect_uid_hash)
    return IDENTITY_UID_MISMATCH;

  return IDENTITY_PROVISIONED;
}

static void populate_info_from_hw(const uint32_t mcu_uid[3],
                                  const nekolab_otp_record_t *otp_rec,
                                  bool hw_locked)
{
  memset(&g_id, 0, sizeof(g_id));
  g_id.mcu_uid[0] = mcu_uid[0];
  g_id.mcu_uid[1] = mcu_uid[1];
  g_id.mcu_uid[2] = mcu_uid[2];
  g_id.uid_hash = id_crc32(mcu_uid, sizeof(g_id.mcu_uid));
  g_id.otp_hw_locked = hw_locked;

  snprintf(g_id.uid_hex, sizeof(g_id.uid_hex), "%08lX%08lX%08lX",
           (unsigned long)mcu_uid[2], (unsigned long)mcu_uid[1], (unsigned long)mcu_uid[0]);
  snprintf(g_id.uid_token, sizeof(g_id.uid_token), "%08lX", (unsigned long)g_id.uid_hash);

  g_id.state = identity_validate_record(otp_rec, mcu_uid, &g_id.otp_blank);
  if (g_id.state == IDENTITY_PROVISIONED)
  {
    strncpy(g_id.sn, otp_rec->sn, sizeof(g_id.sn) - 1U);
    strncpy(g_id.batch, otp_rec->batch, sizeof(g_id.batch) - 1U);
    g_id.hw_rev = otp_rec->hw_rev;
    g_id.mfg_date = otp_rec->mfg_date;
    g_id.flags = otp_rec->flags;
  }
  else
  {
    snprintf(g_id.sn, sizeof(g_id.sn), "NKL-DEV-%s", g_id.uid_token);
    snprintf(g_id.batch, sizeof(g_id.batch), "%s",
             (g_id.state == IDENTITY_UNPROVISIONED) ? "DEV"
             : ((g_id.state == IDENTITY_UID_MISMATCH) ? "CLONE!" : "ERR!"));
    g_id.hw_rev = 0x0100U;
    g_id.mfg_date = 0U;
    g_id.flags = 0U;
  }
}

#ifndef HOST_IDENTITY_TEST
static volatile bool otp_probe_active;
static volatile bool otp_probe_eccd;

/*
 * On STM32C542 silicon, reading virgin (unprogrammed) OTP halfwords asserts
 * FLASH_ECCDETR.ECCD + OTP_ECC and raises an NMI. Guarded probing catches and
 * clears that expected NMI cleanly to detect blank OTP Block 0 without faulting.
 */
void NMI_Handler(void)
{
  if (LL_FLASH_IsActiveFlag_ECCD(FLASH) != 0U)
  {
    const bool is_otp = (LL_FLASH_IsActiveFlag_OTP_ECCD(FLASH) != 0U);
    LL_FLASH_ClearFlag_ECCD(FLASH);
    if (is_otp && otp_probe_active)
    {
      otp_probe_eccd = true;
      return;
    }
  }
  for (;;)
  {
  }
}

static bool otp_wait_ready(uint32_t timeout_ms)
{
  const uint32_t start = HAL_GetTick();
  while (LL_FLASH_IsActiveFlag_BSY(FLASH) != 0U)
  {
    if (HAL_GetTick() - start > timeout_ms) return false;
  }
  return true;
}

static void read_silicon_uid(uint32_t uid_out[3])
{
  const volatile uint32_t *uid = (const volatile uint32_t *)UID_BASE;
  uid_out[0] = uid[0];
  uid_out[1] = uid[1];
  uid_out[2] = uid[2];
}

static bool otp_read_record_safe(nekolab_otp_record_t *out)
{
  /* Probe 16-bit halfwords one by one under NMI_Handler ECCD guard. */
  uint16_t *dst = (uint16_t *)out;
  const volatile uint16_t *src = (const volatile uint16_t *)FLASH_OTP_BASE;
  const size_t halfwords = sizeof(*out) / sizeof(uint16_t);

  LL_FLASH_ClearFlag_ECCD(FLASH);
  otp_probe_eccd = false;
  otp_probe_active = true;
  __DSB();
  for (size_t i = 0; i < halfwords; ++i)
  {
    dst[i] = src[i];
    __DSB();
    if (otp_probe_eccd)
    {
      otp_probe_active = false;
      memset(out, 0xFF, sizeof(*out));
      return false; /* Virgin unprogrammed OTP halfword detected */
    }
  }
  otp_probe_active = false;
  return true;
}

void identity_init(void)
{
  uint32_t uid[3];
  nekolab_otp_record_t rec;
  read_silicon_uid(uid);
  (void)otp_read_record_safe(&rec);
  const bool locked = (HAL_FLASH_ITF_OB_IsLockedOTPBlock(HAL_FLASH, 0U) == HAL_FLASH_ITF_OB_OTP_BLK_LOCKED);
  populate_info_from_hw(uid, &rec, locked);
}

identity_burn_result_t identity_provision_otp(const char *sn,
                                              uint16_t hw_rev,
                                              const char *batch,
                                              uint32_t mfg_date,
                                              uint32_t flags,
                                              const char *uid_token)
{
  identity_init();

  if (uid_token == NULL || strcmp(uid_token, g_id.uid_token) != 0)
    return IDENTITY_BURN_BAD_TOKEN;

  if (!valid_token_str(sn, 4U, IDENTITY_SN_MAX - 1U)
      || !valid_token_str(batch, 1U, IDENTITY_BATCH_MAX - 1U)
      || !valid_mfg_date(mfg_date)
      || hw_rev == 0U)
  {
    return IDENTITY_BURN_BAD_PARAM;
  }

  if (g_id.otp_hw_locked) return IDENTITY_BURN_ALREADY_LOCKED;
  if (!g_id.otp_blank)    return IDENTITY_BURN_NOT_BLANK;
  if (settings_busy() || LL_FLASH_IsActiveFlag_BSY(FLASH) != 0U)
    return IDENTITY_BURN_FLASH_BUSY;

  nekolab_otp_record_t rec;
  identity_build_record(&rec, g_id.mcu_uid, sn, hw_rev, batch, mfg_date, flags | IDENTITY_FLAG_MFG_PASS);

  if (HAL_FLASH_ITF_Unlock(HAL_FLASH) != HAL_OK)
    return IDENTITY_BURN_PROG_FAIL;

  LL_FLASH_ClearFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL | LL_FLASH_FLAG_EOP);

  /* STM32C542 OTP is native 16-bit halfword ECC programmable (no FW bit needed). */
  const uint16_t *src = (const uint16_t *)&rec;
  volatile uint16_t *dst = (volatile uint16_t *)FLASH_OTP_BASE;
  const size_t halfwords = sizeof(rec) / sizeof(uint16_t);
  bool prog_ok = true;

  LL_FLASH_EnableProgramming(FLASH);
  for (size_t i = 0; i < halfwords; ++i)
  {
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    dst[i] = src[i];
    __DSB();
    __set_PRIMASK(primask);

    if (!otp_wait_ready(OTP_TIMEOUT_MS)
        || LL_FLASH_ReadFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL) != 0U)
    {
      prog_ok = false;
      break;
    }
    LL_FLASH_ClearFlag_EOP(FLASH);
  }
  LL_FLASH_DisableProgramming(FLASH);

  nekolab_otp_record_t verify_rec;
  if (!prog_ok || !otp_read_record_safe(&verify_rec) || memcmp(&verify_rec, &rec, sizeof(rec)) != 0)
  {
    LL_FLASH_ClearFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL | LL_FLASH_FLAG_EOP);
    (void)HAL_FLASH_ITF_Lock(HAL_FLASH);
    identity_init();
    return IDENTITY_BURN_PROG_FAIL;
  }

  /* Permanently lock OTP Block 0 in hardware Option Bytes (OTPBLR_PRG bit 0). */
  bool lock_ok = false;
  if (HAL_FLASH_ITF_OB_Unlock(HAL_FLASH) == HAL_OK)
  {
    if (HAL_FLASH_ITF_OB_LockOTPBlock(HAL_FLASH, 0U, 1U) == HAL_OK
        && HAL_FLASH_ITF_OB_Program(HAL_FLASH) == HAL_OK)
    {
      lock_ok = true;
    }
    (void)HAL_FLASH_ITF_OB_Lock(HAL_FLASH);
  }
  (void)HAL_FLASH_ITF_Lock(HAL_FLASH);

  identity_init();
  return lock_ok ? IDENTITY_BURN_OK : IDENTITY_BURN_LOCK_FAIL;
}
#else
/* Host simulation backend for deterministic unit testing without touching real silicon. */
static uint32_t sim_uid[3] = { 0x35303432UL, 0x32363131UL, 0x004E4B4CUL };
static nekolab_otp_record_t sim_otp;
static bool sim_otp_inited;
static bool sim_otp_locked;

void identity_host_reset(const uint32_t uid[3])
{
  if (uid != NULL) memcpy(sim_uid, uid, sizeof(sim_uid));
  memset(&sim_otp, 0xFF, sizeof(sim_otp));
  sim_otp_locked = false;
  sim_otp_inited = true;
  identity_init();
}

void identity_host_inject_otp(const nekolab_otp_record_t *rec, bool locked)
{
  sim_otp = *rec;
  sim_otp_locked = locked;
  sim_otp_inited = true;
  identity_init();
}

void identity_init(void)
{
  if (!sim_otp_inited)
  {
    memset(&sim_otp, 0xFF, sizeof(sim_otp));
    sim_otp_locked = false;
    sim_otp_inited = true;
  }
  populate_info_from_hw(sim_uid, &sim_otp, sim_otp_locked);
}

identity_burn_result_t identity_provision_otp(const char *sn,
                                              uint16_t hw_rev,
                                              const char *batch,
                                              uint32_t mfg_date,
                                              uint32_t flags,
                                              const char *uid_token)
{
  identity_init();
  if (uid_token == NULL || strcmp(uid_token, g_id.uid_token) != 0)
    return IDENTITY_BURN_BAD_TOKEN;
  if (!valid_token_str(sn, 4U, IDENTITY_SN_MAX - 1U)
      || !valid_token_str(batch, 1U, IDENTITY_BATCH_MAX - 1U)
      || !valid_mfg_date(mfg_date)
      || hw_rev == 0U)
    return IDENTITY_BURN_BAD_PARAM;
  if (sim_otp_locked) return IDENTITY_BURN_ALREADY_LOCKED;
  if (!g_id.otp_blank) return IDENTITY_BURN_NOT_BLANK;

  identity_build_record(&sim_otp, sim_uid, sn, hw_rev, batch, mfg_date, flags | IDENTITY_FLAG_MFG_PASS);
  sim_otp_locked = true;
  identity_init();
  return IDENTITY_BURN_OK;
}
#endif

const identity_info_t *identity_info(void)
{
  return &g_id;
}

const char *identity_state_name(identity_state_t state)
{
  switch (state)
  {
    case IDENTITY_UNPROVISIONED: return "DEV_UNPROVISIONED";
    case IDENTITY_PROVISIONED:   return "PROVISIONED";
    case IDENTITY_UID_MISMATCH:  return "UID_MISMATCH";
    case IDENTITY_CORRUPT:       return "CORRUPT";
    default:                     return "UNKNOWN";
  }
}

const char *identity_burn_result_name(identity_burn_result_t res)
{
  switch (res)
  {
    case IDENTITY_BURN_OK:             return "OK";
    case IDENTITY_BURN_BAD_TOKEN:      return "BAD_TOKEN";
    case IDENTITY_BURN_BAD_PARAM:      return "BAD_PARAM";
    case IDENTITY_BURN_ALREADY_LOCKED: return "ALREADY_LOCKED";
    case IDENTITY_BURN_NOT_BLANK:      return "NOT_BLANK";
    case IDENTITY_BURN_FLASH_BUSY:     return "FLASH_BUSY";
    case IDENTITY_BURN_PROG_FAIL:      return "PROG_FAIL";
    case IDENTITY_BURN_LOCK_FAIL:      return "LOCK_FAIL";
    default:                           return "UNKNOWN";
  }
}
