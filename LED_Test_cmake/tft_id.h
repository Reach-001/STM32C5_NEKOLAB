#ifndef TFT_ID_H
#define TFT_ID_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @brief 读回结果，用于区分"控制器活着"和"线路或供电断路"
 */
typedef struct
{
  bool transfer_ok;   ///< SPI 传输本身是否成功
  uint8_t rddid[4];   ///< 0x04 RDDID，第 1 字节为 dummy
  uint8_t rddpm[2];   ///< 0x09 RDDPM，第 1 字节为 dummy
  uint8_t rddmadctl[2]; ///< 0x0A RDDMADCTL
  uint8_t rddcolmod[2]; ///< 0x0B RDDCOLMOD
} tft_id_result_t;

bool tft_id_run(tft_id_result_t *result);
const char *tft_id_describe(const tft_id_result_t *result, char *buffer, size_t size);

#endif /* TFT_ID_H */
