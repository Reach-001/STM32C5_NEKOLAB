#ifndef APP_UI_H
#define APP_UI_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { UI_PREVIOUS, UI_NEXT, UI_ENTER, UI_BACK, UI_HOME } ui_event_t;

void ui_init(void);
void ui_input(ui_event_t event);
bool ui_post_event(ui_event_t event);
bool ui_is_busy(void);
void ui_poll(uint32_t now, bool display_available);

#ifdef __cplusplus
}
#endif

#endif
