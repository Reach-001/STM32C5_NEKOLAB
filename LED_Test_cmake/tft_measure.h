#ifndef TFT_MEASURE_H
#define TFT_MEASURE_H

#include <stdbool.h>

bool tft_measure_start(void);
bool tft_measure_busy(void);
void tft_measure_stop(void);
const char *tft_measure_poll(void);

#endif /* TFT_MEASURE_H */
