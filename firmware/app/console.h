#ifndef APP_CONSOLE_H
#define APP_CONSOLE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool console_init(void);
void console_poll(void);
bool console_busy(void);
void console_report(const char *message);
uint32_t console_rx_errors(void);
void console_uart_counts(uint32_t *rx, uint32_t *tx, uint8_t *last);

#ifdef __cplusplus
}
#endif

#endif
