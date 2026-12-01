#include "uart_debug.h"
#include "console.h"
#include "device.h"
#include "main.h"
#include "stm32c5xx_ll_usart.h"
#include "stm32c5xx_ll_gpio.h"

enum { DEFAULT_BAUD = 4, ACK_TIMEOUT_MS = 5, UART_MONITOR_PORT = 1 };

const uart_port_info_t uart_ports[UART_PORT_COUNT] = {
  {"USART1", "PA9", "PA10", 1, false},
  {"USART2", "PA11", "PA12", 2, true},
  {"UART4", "PA0", "PA1", 4, false},
  {"UART5", "PB13", "PB12", 5, false},
};

const uint32_t uart_bauds[UART_BAUD_COUNT] = {
  9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600,
};
const char *const uart_formats[UART_FORMAT_COUNT] = {"8N1", "8E1", "8O1", "8N2"};

static USART_TypeDef *const instances[UART_PORT_COUNT] = { USART1, USART2, UART4, UART5 };
static const IRQn_Type interrupts[UART_PORT_COUNT] = { USART1_IRQn, USART2_IRQn, UART4_IRQn, UART5_IRQn };
static GPIO_TypeDef *const rx_ports[UART_PORT_COUNT] = { GPIOA, GPIOA, GPIOA, GPIOB };
static const uint32_t rx_pins[UART_PORT_COUNT] = {
  LL_GPIO_PIN_10, LL_GPIO_PIN_12, LL_GPIO_PIN_1, LL_GPIO_PIN_12,
};
static uint32_t (*const get_clock[UART_PORT_COUNT])(void) = {
  HAL_RCC_USART1_GetKernelClkFreq, HAL_RCC_USART2_GetKernelClkFreq,
  HAL_RCC_UART4_GetKernelClkFreq, HAL_RCC_UART5_GetKernelClkFreq,
};

typedef struct
{
  uint8_t baud_index, format, tx_offset;
  bool sending;
  volatile uint32_t rx_bytes, rx_errors;
  volatile uint8_t last_rx;
  volatile bool has_rx;
  uint32_t tx_bytes;
} port_state_t;

static port_state_t state[UART_PORT_COUNT] = {
  {.baud_index = DEFAULT_BAUD}, {.baud_index = DEFAULT_BAUD},
  {.baud_index = DEFAULT_BAUD}, {.baud_index = DEFAULT_BAUD},
};
static const char test_message[] = "STM32C5 UART test\r\n";

static bool configurable(unsigned port)
{
  return port < UART_PORT_COUNT && !uart_ports[port].monitor;
}

uart_port_status_t uart_debug_status(unsigned port)
{
  uart_port_status_t result = {0};
  if (port >= UART_PORT_COUNT)
  {
    return result;
  }
  if (port == UART_MONITOR_PORT)
  {
    result.baud = uart_bauds[DEFAULT_BAUD];
    result.enabled = LL_USART_IsEnabled(USART2) != 0U;
    console_uart_counts(&result.rx_bytes, &result.tx_bytes, &result.last_rx);
    result.has_rx = result.rx_bytes != 0U;
    result.rx_errors = console_rx_errors();
    return result;
  }

  const port_state_t *p = &state[port];
  const uint32_t irq_state = __get_PRIMASK();
  __disable_irq();
  result = (uart_port_status_t){
    .baud = uart_bauds[p->baud_index],
    .rx_bytes = p->rx_bytes, .tx_bytes = p->tx_bytes, .rx_errors = p->rx_errors,
    .format = p->format, .last_rx = p->last_rx,
    .enabled = LL_USART_IsEnabled(instances[port]) != 0U,
    .has_rx = p->has_rx, .sending = p->sending,
  };
  __set_PRIMASK(irq_state);
  return result;
}

static bool tx_busy(unsigned port)
{
  USART_TypeDef *uart = instances[port];
  return state[port].sending ||
         (LL_USART_IsEnabled(uart) != 0U && LL_USART_IsActiveFlag_TC(uart) == 0U);
}

static void disable(unsigned port)
{
  USART_TypeDef *uart = instances[port];
  NVIC_DisableIRQ(interrupts[port]);
  LL_USART_DisableIT_RXNE_RXFNE(uart);
  LL_USART_DisableIT_PE(uart);
  LL_USART_DisableIT_ERROR(uart);
  LL_USART_Disable(uart);
  NVIC_ClearPendingIRQ(interrupts[port]);
}

static bool enable(unsigned port)
{
  USART_TypeDef *uart = instances[port];
  LL_GPIO_SetPinPull(rx_ports[port], rx_pins[port], LL_GPIO_PULL_UP);
  uart->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_PECF;
  LL_USART_Enable(uart);
  const uint32_t start = HAL_GetTick();
  while (LL_USART_IsActiveFlag_TEACK(uart) == 0U || LL_USART_IsActiveFlag_REACK(uart) == 0U)
  {
    if (HAL_GetTick() - start >= ACK_TIMEOUT_MS)
    {
      disable(port);
      return false;
    }
  }
  LL_USART_EnableIT_ERROR(uart);
  LL_USART_EnableIT_PE(uart);
  LL_USART_EnableIT_RXNE_RXFNE(uart);
  NVIC_SetPriority(interrupts[port], 6U);
  NVIC_EnableIRQ(interrupts[port]);
  return true;
}

bool uart_debug_enable(unsigned port, bool enabled)
{
  if (!configurable(port))
  {
    return false;
  }
  if ((LL_USART_IsEnabled(instances[port]) != 0U) == enabled)
  {
    return true;
  }
  if (enabled)
  {
    if (!enable(port)) return false;
  }
  else
  {
    if (tx_busy(port)) return false;
    disable(port);
  }
  device_record(DEVICE_UART_CONFIG, true, uart_ports[port].number);
  return true;
}

static void configure(USART_TypeDef *uart, uint32_t clock, unsigned baud_index, unsigned format)
{
  static const uint32_t parities[] = { LL_USART_PARITY_NONE, LL_USART_PARITY_EVEN, LL_USART_PARITY_ODD, LL_USART_PARITY_NONE };
  const uint32_t parity = parities[format];
  LL_USART_SetDataWidth(uart, parity == LL_USART_PARITY_NONE ? LL_USART_DATAWIDTH_8_BIT : LL_USART_DATAWIDTH_9_BIT);
  LL_USART_SetParity(uart, parity);
  LL_USART_SetStopBitsLength(uart, format == 3U ? LL_USART_STOP_BIT_2 : LL_USART_STOP_BIT_1);
  LL_USART_SetBaudRate(uart, clock, LL_USART_PRESCALER_DIV1, LL_USART_OVERSAMPLING_16, uart_bauds[baud_index]);
}

bool uart_debug_set_format(unsigned port, unsigned baud_index, unsigned format)
{
  if (!configurable(port) || baud_index >= UART_BAUD_COUNT || format >= UART_FORMAT_COUNT || tx_busy(port))
  {
    return false;
  }
  const uint32_t clock = get_clock[port]();
  if (clock == 0U)
  {
    return false;
  }
  USART_TypeDef *uart = instances[port];
  const bool was_enabled = LL_USART_IsEnabled(uart) != 0U;
  disable(port);
  configure(uart, clock, baud_index, format);
  port_state_t *p = &state[port];
  if (was_enabled && !enable(port))
  {
    configure(uart, clock, p->baud_index, p->format);
    (void)enable(port);
    return false;
  }
  p->baud_index = baud_index;
  p->format = format;
  device_record(DEVICE_UART_CONFIG, true, uart_ports[port].number);
  return true;
}

bool uart_debug_test_tx(unsigned port)
{
  if (!configurable(port) || LL_USART_IsEnabled(instances[port]) == 0U || tx_busy(port))
  {
    return false;
  }
  state[port].tx_offset = 0;
  state[port].sending = true;
  device_record(DEVICE_UART_TEST, true, uart_ports[port].number);
  return true;
}

void uart_debug_poll(void)
{
  for (unsigned port = 0; port < UART_PORT_COUNT; ++port)
  {
    USART_TypeDef *uart = instances[port];
    port_state_t *p = &state[port];
    if (!p->sending)
    {
      continue;
    }
    while (p->tx_offset < sizeof(test_message) - 1U && LL_USART_IsActiveFlag_TXE_TXFNF(uart) != 0U)
    {
      LL_USART_TransmitData8(uart, test_message[p->tx_offset++]);
      ++p->tx_bytes;
    }
    if (p->tx_offset == sizeof(test_message) - 1U && LL_USART_IsActiveFlag_TC(uart) != 0U)
    {
      p->sending = false;
    }
  }
}

static void on_rx(unsigned port)
{
  USART_TypeDef *uart = instances[port];
  port_state_t *p = &state[port];
  const uint32_t errors = uart->ISR & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE | USART_ISR_PE);
  if (errors != 0U)
  {
    uart->ICR = errors;  // These four ISR and ICR bits have the same positions.
    ++p->rx_errors;
  }
  while (LL_USART_IsActiveFlag_RXNE_RXFNE(uart) != 0U)
  {
    p->last_rx = LL_USART_ReceiveData8(uart);
    p->has_rx = true;
    ++p->rx_bytes;
  }
}

void USART1_IRQHandler(void) { on_rx(0U); }
void UART4_IRQHandler(void) { on_rx(2U); }
void UART5_IRQHandler(void) { on_rx(3U); }
