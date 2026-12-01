#ifndef APP_EXT_FLASH_H
#define APP_EXT_FLASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
  EXT_FLASH_TEST_IDLE = 0,
  EXT_FLASH_TEST_RUNNING,
  EXT_FLASH_TEST_PASS,
  EXT_FLASH_TEST_FAIL,
} ext_flash_test_state_t;

typedef struct
{
  bool detected;
  uint8_t jedec[3];
  uint8_t uid[8];
  uint32_t capacity_bytes;
  const char *model_name;
  ext_flash_test_state_t test_state;
  uint32_t test_elapsed_ms;
  const char *test_detail;
} ext_flash_info_t;

bool ext_flash_init(void);
void ext_flash_poll(uint32_t now);
const ext_flash_info_t *ext_flash_info(void);
bool ext_flash_busy(void);
bool ext_flash_start_selftest(void);
bool ext_flash_read(uint32_t addr, uint8_t *buf, size_t len);
bool ext_flash_erase_sector_sync(uint32_t addr);
bool ext_flash_write_page_sync(uint32_t addr, const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* APP_EXT_FLASH_H */
