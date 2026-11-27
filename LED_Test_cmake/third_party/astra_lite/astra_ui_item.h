//
// Created by Fir on 24-11-30.
// Ported and scaled to 240x135 TFT for STM32C542CCU6.
//

#ifndef ASTRA_UI_ITEM_H
#define ASTRA_UI_ITEM_H

#include "astra_anim.h"
#include "astra_ui_draw_driver.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern void astra_set_font(const void *_font);

extern bool astra_exit_animation_finished;
extern bool astra_refresh_list_value;
extern bool astra_slider_hit_limit;

/*** 信息栏 ***/
#define INFO_BAR_HEIGHT 24
#define INFO_BAR_OFFSET 20
#define ASTRA_TEXT_MAX  64

typedef struct astra_info_bar_t
{
  char content[ASTRA_TEXT_MAX];
  uint16_t span;
  float y_info_bar, y_info_bar_trg, w_info_bar, w_info_bar_trg;
  bool is_running;
  bool arrived;
  uint32_t time_start;
  uint32_t time;
} astra_info_bar_t;

extern astra_info_bar_t astra_info_bar;

extern void astra_push_info_bar(const char *_content, const uint16_t _span);
/*** 信息栏 ***/

/*** 弹窗 ***/
#define POP_UP_HEIGHT 32
#define POP_UP_OFFSET 24

typedef struct astra_pop_up_t
{
  char content[ASTRA_TEXT_MAX];
  uint16_t span;
  float y_pop_up, y_pop_up_trg, w_pop_up, w_pop_up_trg;
  bool is_running;
  bool arrived;
  uint32_t time_start;
  uint32_t time;
} astra_pop_up_t;

extern astra_pop_up_t astra_pop_up;

extern void astra_push_pop_up(const char *_content, const uint16_t _span);
/*** 弹窗 ***/

/*** 模态确认弹窗 ***/
typedef void (*astra_dialog_cb_t)(int choice); /* 0 = left/cancel, 1 = right/confirm, -1 = back */

typedef enum
{
  ASTRA_DIALOG_PREV = 0,
  ASTRA_DIALOG_NEXT,
  ASTRA_DIALOG_ENTER,
  ASTRA_DIALOG_BACK,
} astra_dialog_act_t;

typedef struct astra_dialog_t
{
  char title[ASTRA_TEXT_MAX];
  char message[ASTRA_TEXT_MAX];
  char btn_left[24];
  char btn_right[24];
  int choice;
  bool open;
  bool closing;
  astra_spring_t y_spring;
  astra_spring_t btn_spring;
  astra_dialog_cb_t cb;
} astra_dialog_t;

extern astra_dialog_t astra_dialog;
extern void astra_push_dialog(const char *title, const char *message,
                              const char *btn_left, const char *btn_right,
                              int default_choice, astra_dialog_cb_t cb);
extern bool astra_dialog_is_open(void);
extern void astra_dialog_input(astra_dialog_act_t act);
/*** 模态确认弹窗 ***/

/*** 列表项 ***/
#define MAX_LIST_CHILD_NUM     12
#define MAX_LIST_LAYER         10
#define SCREEN_HEIGHT          OLED_HEIGHT
#define SCREEN_WIDTH           OLED_WIDTH
#define LIST_ITEM_SPACING      26
#define SELECTOR_HEIGHT        22
#define LIST_ITEM_OFFSET       8
#define LIST_ITEM_LEFT_MARGIN  6
#define LIST_ITEM_RIGHT_MARGIN 22
#define LIST_INFO_BAR_HEIGHT   24
#define LIST_FONT_TOP_MARGIN   27

typedef enum
{
  list_item,
  switch_item,
  slider_item,
  user_item,
  button_item,
} astra_list_item_type_t;

typedef enum
{
  default_icon,
  list_icon,
  switch_icon,
  plus_icon,
  user_icon,
  slider_icon,
  flag_icon,
  power_icon,
  wave_icon,
  note_icon,
  bulb_icon,
  chip_icon,
  gear_icon,
} astra_list_item_icon_t;

typedef struct astra_list_item_t
{
  astra_list_item_type_t type;
  astra_list_item_icon_t icon;
  const char *content;
  const char *badge;       /* Optional right-aligned status label for non-switch/slider items. */
  astra_tone_t tone;       /* Accent tone for selector when this item is selected. */
  astra_tone_t badge_tone; /* Accent tone for right-aligned badge (default ASTRA_TONE_SLATE). */
  bool active_mark;        /* Optional active indicator dot (e.g. active tone mode). */

  uint8_t layer;
  float y_list_item, y_list_item_trg;
  uint8_t child_num;
  struct astra_list_item_t *child_list_item[MAX_LIST_CHILD_NUM];
  struct astra_list_item_t *parent;
} astra_list_item_t;

typedef struct astra_switch_item_t
{
  astra_list_item_t base_item;

  bool *value;
  astra_spring_t knob_spring;
  bool spring_inited;
  void (*init_function)(void);
  void (*exit_function)(void);
} astra_switch_item_t;

typedef struct astra_button_item_t
{
  astra_list_item_t base_item;

  void (*exit_function)(void);
} astra_button_item_t;

typedef struct astra_slider_item_t
{
  astra_list_item_t base_item;

  int16_t *value;
  int16_t value_backup;
  bool is_confirmed;
  bool accel_enabled;
  bool wrap_enabled;
  uint8_t value_step;
  int16_t value_max;
  int16_t value_min;
  astra_roll_t val_roll;
  int16_t last_val;
  bool roll_inited;
  void (*init_function)(void);
  void (*exit_function)(void);
  void (*change_function)(void); /* Optional live callback on increment/decrement. */
  void (*cancel_function)(void); /* Optional silent rollback callback on cancel (falls back to change_function). */
  void (*format_function)(int16_t value, char *buf, size_t size); /* Optional custom display formatter. */
} astra_slider_item_t;

typedef struct astra_user_item_t
{
  astra_list_item_t base_item;

  bool in_user_item;
  bool entering_user_item;
  bool exiting_user_item;
  void (*init_function)(void);
  void (*loop_function)(void);
  void (*exit_function)(void);
  bool user_item_inited;
  bool user_item_looping;
} astra_user_item_t;

extern astra_list_item_t *astra_get_root_list(void);
extern void astra_reset_pools(void);

extern astra_switch_item_t *astra_to_switch_item(astra_list_item_t *_astra_list_item);
extern astra_button_item_t *astra_to_button_item(astra_list_item_t *_astra_list_item);
extern astra_slider_item_t *astra_to_slider_item(astra_list_item_t *_astra_list_item);
extern astra_user_item_t *astra_to_user_item(astra_list_item_t *_astra_list_item);

extern astra_list_item_t *astra_new_list_item(const char *_content, astra_list_item_icon_t icon);
extern astra_list_item_t *astra_new_switch_item(const char *_content, bool *_value, void (*_init_function)(void), void (*_exit_function)(void), astra_list_item_icon_t icon);
extern astra_list_item_t *astra_new_button_item(const char *_content, void (*_exit_function)(void), astra_list_item_icon_t icon);
extern astra_list_item_t *astra_new_slider_item(const char *_content, int16_t *_value, uint8_t _step, int16_t _min, int16_t _max, void (*_init_function)(void), void (*_exit_function)(void), astra_list_item_icon_t icon);
extern astra_list_item_t *astra_new_user_item(const char *_content, void (*_init_function)(void), void (*_loop_function)(void), void (*_exit_function)(void), astra_list_item_icon_t icon);

extern void astra_item_set_tone(astra_list_item_t *_item, astra_tone_t tone);
extern void astra_item_set_badge(astra_list_item_t *_item, const char *badge);
extern void astra_item_set_badge_tone(astra_list_item_t *_item, astra_tone_t tone);
extern void astra_item_set_active(astra_list_item_t *_item, bool active);
extern void astra_slider_set_change_callback(astra_list_item_t *_item, void (*_change_function)(void));
extern void astra_slider_set_cancel_callback(astra_list_item_t *_item, void (*_cancel_function)(void));
extern void astra_slider_set_formatter(astra_list_item_t *_item, void (*_format_function)(int16_t value, char *buf, size_t size));
extern void astra_slider_set_accel(astra_list_item_t *_item, bool enabled);
extern void astra_slider_set_wrap(astra_list_item_t *_item, bool enabled);

extern bool astra_push_item_to_list(astra_list_item_t *_parent, astra_list_item_t *_child);
/*** 列表项 ***/

/*** 选择器 ***/
typedef struct astra_selector_t
{
  float y_selector, y_selector_trg, w_selector, w_selector_trg, h_selector, h_selector_trg;
  astra_spring_t y_lead, y_trail, w_spring, x_wobble;
  bool springs_inited;
  uint8_t selected_index;
  astra_list_item_t *selected_item;
} astra_selector_t;

extern astra_selector_t astra_selector;
extern astra_selector_t *astra_get_selector(void);
extern bool astra_bind_item_to_selector(astra_list_item_t *_item);
extern void astra_selector_go_next_item(void);
extern void astra_selector_go_prev_item(void);
extern void astra_selector_jump_to_selected_item(void);
extern void astra_selector_exit_current_item(void);
extern void astra_selector_go_root(void);
/*** 选择器 ***/

/*** 相机 ***/
typedef struct astra_camera_t
{
  float x_camera, x_camera_trg, y_camera, y_camera_trg;
  astra_selector_t *selector;
} astra_camera_t;

extern astra_camera_t astra_camera;
extern astra_camera_t *astra_get_camera(void);
extern void astra_bind_selector_to_camera(astra_selector_t *_selector);
/*** 相机 ***/

#ifdef __cplusplus
}
#endif

#endif /* ASTRA_UI_ITEM_H */
