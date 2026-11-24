#ifndef TFT_PROBE_H
#define TFT_PROBE_H

#include <stdbool.h>

bool tft_probe_start(void);
const char *tft_probe_poll(void);
bool tft_probe_busy(void);

#endif /* TFT_PROBE_H */
