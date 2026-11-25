#ifndef TFT_TEST_H
#define TFT_TEST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { LCD_WIDTH = 240, LCD_HEIGHT = 135 };

bool tft_test_request(void);
const char *tft_test_poll(void);
bool tft_test_idle(void);
void tft_test_invalidate(void);

void tft_test_prepare(void);
bool tft_test_ready(void);
bool tft_test_needs_cpu(void);
bool tft_test_take_pattern_sent(void);
bool tft_use_default_bus(void);
bool tft_dma_enabled(void);
bool tft_dma_busy(void);
void tft_dma_wait(void);
bool tft_write_rgb565(uint16_t x, uint16_t y, uint16_t width, uint16_t height, const uint8_t *pixels);
bool tft_write_rgb565_async(uint16_t x, uint16_t y, uint16_t width, uint16_t height, const uint8_t *pixels);

#ifdef __cplusplus
}
#endif

#endif /* TFT_TEST_H */
