#ifndef APP_UART_DEBUG_H
#define APP_UART_DEBUG_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { UART_PORT_COUNT = 4, UART_BAUD_COUNT = 8, UART_FORMAT_COUNT = 4 };

typedef struct
{
  const char *name, *tx_pin, *rx_pin;
  uint8_t number;
  bool monitor;
} uart_port_info_t;

typedef struct
{
  uint32_t baud, rx_bytes, tx_bytes, rx_errors;
  uint8_t format, last_rx;
  bool enabled, has_rx, sending;
} uart_port_status_t;

extern const uart_port_info_t uart_ports[UART_PORT_COUNT];
extern const uint32_t uart_bauds[UART_BAUD_COUNT];
extern const char *const uart_formats[UART_FORMAT_COUNT];

uart_port_status_t uart_debug_status(unsigned port);
bool uart_debug_enable(unsigned port, bool enabled);
bool uart_debug_set_format(unsigned port, unsigned baud_index, unsigned format);
bool uart_debug_test_tx(unsigned port);
void uart_debug_poll(void);

#ifdef __cplusplus
}
#endif

#endif
