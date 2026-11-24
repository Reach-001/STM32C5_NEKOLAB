/**
 * @file    tft_id.c
 * @brief   读取 ST7789 的 ID 和状态寄存器，判断控制器是否真的在响应
 * @date    2026-11-23
 * @note    前面的实验已经排除了窗口参数、旋转、反显和 SPI 速率，剩下的分歧
 *          只有两种：SDA 只是把 MCU 的电平送到了焊盘（线路通但控制器没活），
 *          或者控制器活着却因为别的原因不显示。读寄存器能一次问清楚。
 *
 *          ST7789 的读操作需要 SDA 反向传输，因此临时把 SPI1 切成半双工
 *          （COMM 位，只用 SCK + MOSI 两根线），由外设自己在接收阶段把
 *          MOSI 引脚转为输入，避免 MCU 推挽输出和面板输出对顶。
 */

#include "tft_id.h"
#include "mx_gpio_default.h"
#include "mx_spi1.h"

#include <stdio.h>

enum
{
  ST7789_SLPOUT = 0x11,
  ST7789_RDDID = 0x04,
  ST7789_RDDPM = 0x09,
  ST7789_RDDMADCTL = 0x0A,
  ST7789_RDDCOLMOD = 0x0B,
  ID_RESET_PULSE_MS = 100,
  ID_RESET_WAIT_MS = 200,
  ID_SLPOUT_WAIT_MS = 120,
  ID_SPI_TIMEOUT_MS = 10
};

/**
 * @brief   发送一条命令（DC 低）
 */
static bool id_command(uint8_t command)
{
  hal_spi_handle_t *spi = mx_spi1_gethandle();
  HAL_GPIO_WritePin(TFT_DC_PORT, TFT_DC_PIN, HAL_GPIO_PIN_RESET);
  return HAL_SPI_Transmit(spi, &command, 1U, ID_SPI_TIMEOUT_MS) == HAL_OK;
}

/**
 * @brief   发命令后按字节读回参数（DC 高）
 * @param[in]  command 命令字
 * @param[out] buffer  读回缓冲区
 * @param[in]  count   读取字节数
 * @note    调用前 SPI1 必须已切成半双工，由外设在接收阶段接管 MOSI 引脚方向。
 */
static bool id_read(uint8_t command, uint8_t *buffer, uint32_t count)
{
  hal_spi_handle_t *spi = mx_spi1_gethandle();
  if (!id_command(command))
  {
    return false;
  }
  HAL_GPIO_WritePin(TFT_DC_PORT, TFT_DC_PIN, HAL_GPIO_PIN_SET);
  return HAL_SPI_Receive(spi, buffer, count, ID_SPI_TIMEOUT_MS) == HAL_OK;
}

/**
 * @brief   硬件复位面板并退出睡眠，保证读回的是已知状态
 * @note    阻塞约 420 ms。这是一条用户显式触发的诊断命令，
 *          主循环的串口 ORE 标志每轮都会清除，短暂阻塞可以接受。
 */
static void id_reset(void)
{
  HAL_GPIO_WritePin(TFT_RST_PORT, TFT_RST_PIN, HAL_GPIO_PIN_RESET);
  HAL_Delay(ID_RESET_PULSE_MS);
  HAL_GPIO_WritePin(TFT_RST_PORT, TFT_RST_PIN, HAL_GPIO_PIN_SET);
  HAL_Delay(ID_RESET_WAIT_MS);
  (void)id_command(ST7789_SLPOUT);
  HAL_Delay(ID_SLPOUT_WAIT_MS);
}

/**
 * @brief   执行一次完整的 ID 读取
 * @param[out] result 读回结果
 * @return  true: 流程完成（不代表控制器有应答，要看 result 内容）
 * @note    RDDID 固定读 4 字节，第 1 字节为 dummy；其余寄存器 1 字节 dummy
 *          + 1 字节数据（ST7789V 数据手册 §9.2）。
 */
bool tft_id_run(tft_id_result_t *result)
{
  hal_spi_handle_t *spi = mx_spi1_gethandle();
  result->transfer_ok = false;

  id_reset();

  /* 切到半双工，读操作需要 SDA 反向 */
  if (HAL_SPI_SetDirection(spi, HAL_SPI_DIRECTION_HALF_DUPLEX) != HAL_OK)
  {
    return false;
  }

  const bool ok = id_read(ST7789_RDDID, result->rddid, sizeof(result->rddid))
                  && id_read(ST7789_RDDPM, result->rddpm, sizeof(result->rddpm))
                  && id_read(ST7789_RDDMADCTL, result->rddmadctl, sizeof(result->rddmadctl))
                  && id_read(ST7789_RDDCOLMOD, result->rddcolmod, sizeof(result->rddcolmod));

  /* 恢复单向发送：ST7789 默认只写，避免半双工残留影响后续刷屏 */
  const hal_status_t restore = HAL_SPI_SetDirection(spi, HAL_SPI_DIRECTION_SIMPLEX_TX);

  result->transfer_ok = ok && (restore == HAL_OK);
  return result->transfer_ok;
}

/**
 * @brief   把读回结果整理成一行串口信息
 * @param[in]  result 读回结果
 * @param[out] buffer 输出缓冲区，建议不小于 128 字节
 * @param[in]  size   缓冲区大小
 * @return  指向 buffer 的指针，可直接送串口
 */
const char *tft_id_describe(const tft_id_result_t *result, char *buffer, size_t size)
{
  if (!result->transfer_ok)
  {
    (void)snprintf(buffer, size, "TFT id: SPI transfer failed\r\n");
    return buffer;
  }

  const uint8_t *id = result->rddid;

  (void)snprintf(buffer, size,
                 "TFT id: RDDID %02X %02X %02X %02X | PM %02X | MADCTL %02X | COLMOD %02X\r\n",
                 (unsigned int)id[0], (unsigned int)id[1],
                 (unsigned int)id[2], (unsigned int)id[3],
                 (unsigned int)result->rddpm[1],
                 (unsigned int)result->rddmadctl[1],
                 (unsigned int)result->rddcolmod[1]);
  return buffer;
}
