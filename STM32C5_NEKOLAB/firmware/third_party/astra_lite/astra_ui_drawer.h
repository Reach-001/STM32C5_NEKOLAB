//
// Created by forpaindream on 25-1-20.
// Ported for STM32C542CCU6.
//

#ifndef ASTRA_UI_DRAWER_H
#define ASTRA_UI_DRAWER_H

#include "astra_ui_item.h"

#ifdef __cplusplus
extern "C" {
#endif

extern uint8_t astra_exit_animation_status;
extern void astra_draw_exit_animation(void);
extern void astra_draw_info_bar(void);
extern void astra_draw_pop_up(void);
extern void astra_draw_dialog(void);
extern void astra_draw_list_appearance(void);
extern void astra_draw_list_item(void);
extern void astra_draw_list_icon(astra_list_item_icon_t icon, int16_t x, int16_t y);
extern void astra_draw_selector(void);
extern void astra_draw_widget(void);
extern void astra_draw_list(void);

#ifdef __cplusplus
}
#endif

#endif /* ASTRA_UI_DRAWER_H */
