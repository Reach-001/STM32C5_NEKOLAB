#ifndef NEKOLAB_IDENTITY_H
#define NEKOLAB_IDENTITY_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef NEKOLAB_FW_VERSION
#define NEKOLAB_FW_VERSION "v1.0.0"
#endif

#ifndef NEKOLAB_GIT_HASH
#define NEKOLAB_GIT_HASH "dev"
#endif

#define NEKOLAB_PRODUCT_NAME "STM32C5 NEKOLAB"
#define NEKOLAB_SHORT_NAME   "NEKOLAB"

enum
{
  IDENTITY_SN_MAX    = 20U,
  IDENTITY_BATCH_MAX = 12U,
  IDENTITY_FLAG_MFG_PASS = (1UL << 0U),
  IDENTITY_FLAG_FOUNDERS = (1UL << 1U),
};

typedef enum
{
  IDENTITY_UNPROVISIONED = 0, /* Blank OTP Block 0; using deterministic UID-derived dev SN */
  IDENTITY_PROVISIONED,       /* Valid CRC32 + UID-bound record in OTP Block 0 */
  IDENTITY_UID_MISMATCH,      /* OTP record does not match this chip's 96-bit silicon UID */
  IDENTITY_CORRUPT,           /* Non-blank OTP Block 0 with invalid magic or CRC32 */
} identity_state_t;

/* Fixed 64-byte factory record stored in STM32C542 hardware OTP Block 0 (0x08FFE000, 192 B). */
typedef struct __attribute__((aligned(4)))
{
  uint32_t magic;                  /* 0x4E4B4C42 ("NKLB") */
  uint16_t schema_ver;             /* 1 */
  uint16_t hw_rev;                 /* BCD/major.minor: 0x0100 = v1.0, 0x0102 = v1.2 */
  char     sn[IDENTITY_SN_MAX];    /* NUL-terminated ASCII SN, e.g. "NKL-2611-0001" */
  char     batch[IDENTITY_BATCH_MAX]; /* NUL-terminated edition/batch, e.g. "FOUNDERS" */
  uint32_t mfg_date;               /* YYYYMMDD, e.g. 20261127 */
  uint32_t uid_hash;               /* CRC32 of this chip's 96-bit silicon UID (anti-clone) */
  uint32_t flags;                  /* IDENTITY_FLAG_* */
  uint32_t reserved[2];            /* 0xFFFFFFFF */
  uint32_t crc32;                  /* CRC32 over bytes [0..59] */
} nekolab_otp_record_t;

typedef struct
{
  identity_state_t state;
  bool otp_blank;
  bool otp_hw_locked;              /* Hardware Option Byte OTPBLR Block 0 lock bit */
  uint32_t mcu_uid[3];             /* 96-bit ST factory silicon UID (0x08FFF800) */
  uint32_t uid_hash;               /* CRC32 of mcu_uid[0..2] */
  char uid_hex[25];                /* 24 uppercase hex chars */
  char uid_token[9];               /* 8-hex confirmation token derived from uid_hash */
  char sn[IDENTITY_SN_MAX];        /* Provisioned OTP SN or fallback "NKL-DEV-<UID8>" */
  char batch[IDENTITY_BATCH_MAX];  /* Provisioned batch or "DEV" */
  uint16_t hw_rev;                 /* Provisioned hw_rev or 0x0100 */
  uint32_t mfg_date;               /* YYYYMMDD or 0 */
  uint32_t flags;
} identity_info_t;

typedef enum
{
  IDENTITY_BURN_OK = 0,
  IDENTITY_BURN_BAD_TOKEN,         /* Confirmation token did not match this chip's UID */
  IDENTITY_BURN_BAD_PARAM,         /* Invalid SN / batch / hw_rev / date format */
  IDENTITY_BURN_ALREADY_LOCKED,    /* Hardware OTP Block 0 is already permanently locked */
  IDENTITY_BURN_NOT_BLANK,         /* OTP Block 0 already contains programmed data */
  IDENTITY_BURN_FLASH_BUSY,        /* Flash controller busy (e.g. settings write in progress) */
  IDENTITY_BURN_PROG_FAIL,         /* Hardware OTP programming or readback verification failed */
  IDENTITY_BURN_LOCK_FAIL,         /* OTP programmed OK, but OB permanent lock commit failed */
} identity_burn_result_t;

void identity_init(void);
const identity_info_t *identity_info(void);
const char *identity_state_name(identity_state_t state);
const char *identity_burn_result_name(identity_burn_result_t res);

/* Parse "1.0" or "v1.2" into packed 0x0100 / 0x0102. Returns false if invalid. */
bool identity_parse_hw_rev(const char *str, uint16_t *out_rev);

/* Format packed hw_rev (e.g. 0x0100) into "v1.0". */
void identity_format_hw_rev(uint16_t rev, char *buf, uint32_t size);

/*
 * Burn factory identity into STM32C542 hardware OTP Block 0 (0x08FFE000) and
 * permanently lock Block 0 via Option Byte OTPBLR. IRREVERSIBLE IN SILICON!
 */
identity_burn_result_t identity_provision_otp(const char *sn,
                                              uint16_t hw_rev,
                                              const char *batch,
                                              uint32_t mfg_date,
                                              uint32_t flags,
                                              const char *uid_token);

/* Host/unit-test helpers (no-op on target MCU unless HOST_IDENTITY_TEST is defined). */
void identity_build_record(nekolab_otp_record_t *out,
                           const uint32_t mcu_uid[3],
                           const char *sn,
                           uint16_t hw_rev,
                           const char *batch,
                           uint32_t mfg_date,
                           uint32_t flags);
identity_state_t identity_validate_record(const nekolab_otp_record_t *rec,
                                          const uint32_t mcu_uid[3],
                                          bool *out_blank);

#ifdef __cplusplus
}
#endif

#endif /* NEKOLAB_IDENTITY_H */
