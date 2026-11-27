//
// Created by Fir on 24-11-30.
// Ported and bug-fixed for STM32C542CCU6.
//

#include "astra_ui_item.h"
#include "astra_ui_core.h"

#include <string.h>

/* Static zero-heap object pools for deterministic bare-metal RAM allocation. */
enum {
  ASTRA_POOL_LIST_MAX   = 20,
  ASTRA_POOL_SWITCH_MAX = 12,
  ASTRA_POOL_BUTTON_MAX = 16,
  ASTRA_POOL_SLIDER_MAX = 24,
  ASTRA_POOL_USER_MAX   = 16,
};

static astra_list_item_t   pool_root;
static bool                pool_root_init;
static astra_list_item_t   pool_list[ASTRA_POOL_LIST_MAX];
static astra_switch_item_t pool_switch[ASTRA_POOL_SWITCH_MAX];
static astra_button_item_t pool_button[ASTRA_POOL_BUTTON_MAX];
static astra_slider_item_t pool_slider[ASTRA_POOL_SLIDER_MAX];
static astra_user_item_t   pool_user[ASTRA_POOL_USER_MAX];
static uint8_t pool_list_used, pool_switch_used, pool_button_used, pool_slider_used, pool_user_used;

void astra_reset_pools(void)
{
  memset(&pool_root, 0, sizeof(pool_root));
  pool_root_init = false;
  pool_list_used = 0U;
  pool_switch_used = 0U;
  pool_button_used = 0U;
  pool_slider_used = 0U;
  pool_user_used = 0U;
  memset(&astra_dialog, 0, sizeof(astra_dialog));
  astra_selector.springs_inited = false;
}

static const void *astra_font = NULL;

void astra_set_font(const void *_font)
{
  if (_font != astra_font)
  {
    astra_font = _font;
    oled_set_font(_font);
  }
}

static void copy_text(char *dst, size_t dst_size, const char *src)
{
  if (dst_size == 0) return;
  if (src == NULL)
  {
    dst[0] = '\0';
    return;
  }
  strncpy(dst, src, dst_size - 1U);
  dst[dst_size - 1U] = '\0';
}

astra_info_bar_t astra_info_bar = {
  .content = "",
  .span = 1,
  .y_info_bar = -(INFO_BAR_HEIGHT + 12),
  .y_info_bar_trg = -(INFO_BAR_HEIGHT + 12),
  .w_info_bar = 80,
  .w_info_bar_trg = 80,
  .is_running = false,
  .arrived = false,
  .time_start = 0,
  .time = 1
};

void astra_push_info_bar(const char *_content, const uint16_t _span)
{
  copy_text(astra_info_bar.content, sizeof(astra_info_bar.content), _content);
  astra_info_bar.span = _span;
  astra_info_bar.time = get_ticks();
  astra_info_bar.time_start = astra_info_bar.time;
  astra_info_bar.arrived = (astra_info_bar.y_info_bar == 0.0f);
  astra_info_bar.y_info_bar_trg = 0.0f;
  astra_info_bar.is_running = true;

  astra_set_font(u8g2_font_my_chinese);
  int16_t w = oled_get_UTF8_width(astra_info_bar.content) + INFO_BAR_OFFSET;
  if (w > OLED_WIDTH - 16) w = OLED_WIDTH - 16;
  astra_info_bar.w_info_bar_trg = (float)w;
}

astra_pop_up_t astra_pop_up = {
  .content = "",
  .span = 1,
  .y_pop_up = -(POP_UP_HEIGHT + 12),
  .y_pop_up_trg = -(POP_UP_HEIGHT + 12),
  .w_pop_up = 90,
  .w_pop_up_trg = 90,
  .is_running = false,
  .arrived = false,
  .time_start = 0,
  .time = 1
};

void astra_push_pop_up(const char *_content, const uint16_t _span)
{
  const float target_y = (float)((OLED_HEIGHT - POP_UP_HEIGHT) / 2 - 4);
  copy_text(astra_pop_up.content, sizeof(astra_pop_up.content), _content);
  astra_pop_up.span = _span;
  astra_pop_up.time = get_ticks();
  astra_pop_up.time_start = astra_pop_up.time;
  astra_pop_up.arrived = (astra_pop_up.y_pop_up == target_y);
  astra_pop_up.y_pop_up_trg = target_y;
  astra_pop_up.is_running = true;

  astra_set_font(u8g2_font_my_chinese);
  int16_t w = oled_get_UTF8_width(astra_pop_up.content) + POP_UP_OFFSET;
  if (w > OLED_WIDTH - 20) w = OLED_WIDTH - 20;
  astra_pop_up.w_pop_up_trg = (float)w;
}

astra_dialog_t astra_dialog;

void astra_push_dialog(const char *title, const char *message,
                       const char *btn_left, const char *btn_right,
                       int default_choice, astra_dialog_cb_t cb)
{
  copy_text(astra_dialog.title, sizeof(astra_dialog.title), title);
  copy_text(astra_dialog.message, sizeof(astra_dialog.message), message);
  copy_text(astra_dialog.btn_left, sizeof(astra_dialog.btn_left), btn_left != NULL ? btn_left : "Cancel");
  copy_text(astra_dialog.btn_right, sizeof(astra_dialog.btn_right), btn_right != NULL ? btn_right : "OK");
  astra_dialog.choice = (default_choice == 1) ? 1 : 0;
  astra_dialog.cb = cb;
  astra_dialog.open = true;
  astra_dialog.closing = false;
  astra_spring_init(&astra_dialog.y_spring, ASTRA_MOTION_BOUNCY, (float)(OLED_HEIGHT + 16), 1.0f);
  astra_spring_set(&astra_dialog.y_spring, 24.0f);
  astra_spring_init(&astra_dialog.btn_spring, ASTRA_MOTION_SNAPPY, (float)astra_dialog.choice, 100.0f);
}

bool astra_dialog_is_open(void)
{
  return astra_dialog.open;
}

void astra_dialog_input(astra_dialog_act_t act)
{
  if (!astra_dialog.open) return;
  if (act == ASTRA_DIALOG_PREV || act == ASTRA_DIALOG_NEXT)
  {
    astra_dialog.choice ^= 1;
    astra_spring_set(&astra_dialog.btn_spring, (float)astra_dialog.choice);
    return;
  }
  const int result = (act == ASTRA_DIALOG_ENTER) ? astra_dialog.choice : -1;
  astra_dialog_cb_t cb = astra_dialog.cb;
  astra_dialog.open = false;
  astra_dialog.closing = true;
  astra_dialog.cb = NULL;
  astra_spring_set(&astra_dialog.y_spring, (float)(OLED_HEIGHT + 24));
  if (cb != NULL) cb(result);
}

astra_switch_item_t *astra_to_switch_item(astra_list_item_t *_astra_list_item)
{
  if (_astra_list_item != NULL && _astra_list_item->type == switch_item)
    return (astra_switch_item_t *)_astra_list_item;
  return (astra_switch_item_t *)astra_get_root_list();
}

astra_button_item_t *astra_to_button_item(astra_list_item_t *_astra_list_item)
{
  if (_astra_list_item != NULL && _astra_list_item->type == button_item)
    return (astra_button_item_t *)_astra_list_item;
  return (astra_button_item_t *)astra_get_root_list();
}

astra_slider_item_t *astra_to_slider_item(astra_list_item_t *_astra_list_item)
{
  if (_astra_list_item != NULL && _astra_list_item->type == slider_item)
    return (astra_slider_item_t *)_astra_list_item;
  return (astra_slider_item_t *)astra_get_root_list();
}

astra_user_item_t *astra_to_user_item(astra_list_item_t *_astra_list_item)
{
  if (_astra_list_item != NULL && _astra_list_item->type == user_item)
    return (astra_user_item_t *)_astra_list_item;
  return (astra_user_item_t *)astra_get_root_list();
}

astra_list_item_t *astra_get_root_list(void)
{
  if (!pool_root_init)
  {
    memset(&pool_root, 0, sizeof(pool_root));
    pool_root.type = list_item;
    pool_root.content = "STM32C5";
    pool_root_init = true;
  }
  return &pool_root;
}

astra_list_item_t *astra_new_list_item(const char *_content, astra_list_item_icon_t icon)
{
  if (pool_list_used >= ASTRA_POOL_LIST_MAX) return NULL;
  astra_list_item_t *_item = &pool_list[pool_list_used++];
  memset(_item, 0, sizeof(astra_list_item_t));
  _item->type = list_item;
  _item->content = _content;
  _item->icon = (icon == default_icon) ? list_icon : icon;
  _item->tone = ASTRA_TONE_BLUE;
  _item->badge_tone = ASTRA_TONE_SLATE;
  return _item;
}

astra_list_item_t *astra_new_switch_item(const char *_content, bool *_value, void (*_init_function)(void), void (*_exit_function)(void), astra_list_item_icon_t icon)
{
  if (pool_switch_used >= ASTRA_POOL_SWITCH_MAX) return NULL;
  astra_switch_item_t *_item = &pool_switch[pool_switch_used++];
  memset(_item, 0, sizeof(astra_switch_item_t));
  _item->base_item.type = switch_item;
  _item->base_item.content = _content;
  _item->base_item.icon = (icon == default_icon) ? switch_icon : icon;
  _item->base_item.tone = ASTRA_TONE_MINT;
  _item->base_item.badge_tone = ASTRA_TONE_SLATE;
  _item->value = _value;
  _item->init_function = _init_function;
  _item->exit_function = _exit_function;
  return (astra_list_item_t *)_item;
}

astra_list_item_t *astra_new_button_item(const char *_content, void (*_exit_function)(void), astra_list_item_icon_t icon)
{
  if (pool_button_used >= ASTRA_POOL_BUTTON_MAX) return NULL;
  astra_button_item_t *_item = &pool_button[pool_button_used++];
  memset(_item, 0, sizeof(astra_button_item_t));
  _item->base_item.type = button_item;
  _item->base_item.content = _content;
  _item->base_item.icon = (icon == default_icon) ? plus_icon : icon;
  _item->base_item.tone = ASTRA_TONE_AMBER;
  _item->base_item.badge_tone = ASTRA_TONE_SLATE;
  _item->exit_function = _exit_function;
  return (astra_list_item_t *)_item;
}

astra_list_item_t *astra_new_slider_item(const char *_content, int16_t *_value, uint8_t _step, int16_t _min, int16_t _max, void (*_init_function)(void), void (*_exit_function)(void), astra_list_item_icon_t icon)
{
  if (pool_slider_used >= ASTRA_POOL_SLIDER_MAX) return NULL;
  astra_slider_item_t *_item = &pool_slider[pool_slider_used++];
  memset(_item, 0, sizeof(astra_slider_item_t));
  _item->base_item.type = slider_item;
  _item->base_item.content = _content;
  _item->base_item.icon = (icon == default_icon) ? slider_icon : icon;
  _item->base_item.tone = ASTRA_TONE_MINT;
  _item->base_item.badge_tone = ASTRA_TONE_SLATE;
  _item->value = _value;
  _item->value_step = _step;
  _item->value_min = _min;
  _item->value_max = _max;
  _item->init_function = _init_function;
  _item->exit_function = _exit_function;
  return (astra_list_item_t *)_item;
}

astra_list_item_t *astra_new_user_item(const char *_content, void (*_init_function)(void), void (*_loop_function)(void), void (*_exit_function)(void), astra_list_item_icon_t icon)
{
  if (pool_user_used >= ASTRA_POOL_USER_MAX) return NULL;
  astra_user_item_t *_item = &pool_user[pool_user_used++];
  memset(_item, 0, sizeof(astra_user_item_t));
  _item->base_item.type = user_item;
  _item->base_item.content = _content;
  _item->base_item.icon = (icon == default_icon) ? user_icon : icon;
  _item->base_item.tone = ASTRA_TONE_ROSE;
  _item->base_item.badge_tone = ASTRA_TONE_SLATE;
  _item->init_function = _init_function;
  _item->loop_function = _loop_function;
  _item->exit_function = _exit_function;
  return (astra_list_item_t *)_item;
}

void astra_item_set_tone(astra_list_item_t *_item, astra_tone_t tone)
{
  if (_item != NULL) _item->tone = tone;
}

void astra_item_set_badge(astra_list_item_t *_item, const char *badge)
{
  if (_item != NULL) _item->badge = badge;
}

void astra_item_set_badge_tone(astra_list_item_t *_item, astra_tone_t tone)
{
  if (_item != NULL) _item->badge_tone = tone;
}

void astra_item_set_active(astra_list_item_t *_item, bool active)
{
  if (_item != NULL) _item->active_mark = active;
}

void astra_slider_set_change_callback(astra_list_item_t *_item, void (*_change_function)(void))
{
  if (_item != NULL && _item->type == slider_item)
    astra_to_slider_item(_item)->change_function = _change_function;
}

void astra_slider_set_cancel_callback(astra_list_item_t *_item, void (*_cancel_function)(void))
{
  if (_item != NULL && _item->type == slider_item)
    astra_to_slider_item(_item)->cancel_function = _cancel_function;
}

void astra_slider_set_formatter(astra_list_item_t *_item, void (*_format_function)(int16_t value, char *buf, size_t size))
{
  if (_item != NULL && _item->type == slider_item)
    astra_to_slider_item(_item)->format_function = _format_function;
}

void astra_slider_set_accel(astra_list_item_t *_item, bool enabled)
{
  if (_item != NULL && _item->type == slider_item)
    astra_to_slider_item(_item)->accel_enabled = enabled;
}

void astra_slider_set_wrap(astra_list_item_t *_item, bool enabled)
{
  if (_item != NULL && _item->type == slider_item)
    astra_to_slider_item(_item)->wrap_enabled = enabled;
}

astra_selector_t astra_selector = {0};

astra_selector_t *astra_get_selector(void)
{
  return &astra_selector;
}

bool astra_bind_item_to_selector(astra_list_item_t *_item)
{
  if (_item == NULL || _item->parent == NULL) return false;

  uint8_t _temp_index = 0;
  for (uint8_t i = 0; i < _item->parent->child_num; i++)
  {
    if (_item->parent->child_list_item[i] == _item)
    {
      _temp_index = i;
      break;
    }
  }

  if (astra_selector.selected_item == NULL)
  {
    astra_selector.y_selector = (float)SCREEN_HEIGHT;
    astra_selector.h_selector = (float)SCREEN_HEIGHT;
  }
  astra_selector.selected_index = _temp_index;
  astra_selector.selected_item = _item;

  return true;
}

bool astra_refresh_list_value = true;
bool astra_slider_hit_limit = false;

static uint32_t slider_last_tick;
static int8_t slider_last_dir;

static int32_t compute_slider_delta(const astra_slider_item_t *slider, int8_t dir)
{
  const uint32_t now = get_ticks();
  int32_t mult = 1;
  if (slider->accel_enabled && slider_last_dir == dir)
  {
    const uint32_t dt = now - slider_last_tick;
    const int32_t span = (int32_t)slider->value_max - (int32_t)slider->value_min;
    if (span > 200)
    {
      if (dt < 50U)       mult = 200;
      else if (dt < 90U)  mult = 50;
      else if (dt < 145U) mult = 10;
    }
    else
    {
      if (dt < 45U)       mult = 10;
      else if (dt < 85U)  mult = 5;
      else if (dt < 145U) mult = 2;
    }
  }
  slider_last_tick = now;
  slider_last_dir = dir;
  return (int32_t)slider->value_step * mult;
}

void astra_selector_go_next_item(void)
{
  if (!in_astra || astra_selector.selected_item == NULL || !astra_exit_animation_finished) return;

  if (astra_selector.selected_item->type == slider_item && astra_to_slider_item(astra_selector.selected_item)->is_confirmed)
  {
    astra_slider_item_t *_slider = astra_to_slider_item(astra_selector.selected_item);
    int32_t next = (int32_t)(*_slider->value) + compute_slider_delta(_slider, 1);
    if (next > _slider->value_max)
    {
      if (_slider->wrap_enabled)
      {
        next = _slider->value_min;
      }
      else
      {
        next = _slider->value_max;
        if (*_slider->value == _slider->value_max)
        {
          astra_slider_hit_limit = true;
          astra_spring_kick(&astra_selector.x_wobble, 180.0f);
          return;
        }
      }
    }
    *_slider->value = (int16_t)next;
    if (_slider->change_function != NULL) _slider->change_function();
    return;
  }

  if (astra_selector.selected_item->type == user_item && astra_to_user_item(astra_selector.selected_item)->in_user_item)
    return;

  astra_refresh_list_value = true;

  astra_list_item_t *parent = astra_selector.selected_item->parent;
  if (parent == NULL || parent->child_num == 0) return;

  if (astra_selector.selected_index + 1U >= parent->child_num)
  {
    astra_selector.selected_index = 0;
    astra_selector.selected_item = parent->child_list_item[0];
    return;
  }

  astra_selector.selected_item = parent->child_list_item[++astra_selector.selected_index];
}

void astra_selector_go_prev_item(void)
{
  if (!in_astra || astra_selector.selected_item == NULL || !astra_exit_animation_finished) return;

  if (astra_selector.selected_item->type == slider_item && astra_to_slider_item(astra_selector.selected_item)->is_confirmed)
  {
    astra_slider_item_t *_slider = astra_to_slider_item(astra_selector.selected_item);
    int32_t prev = (int32_t)(*_slider->value) - compute_slider_delta(_slider, -1);
    if (prev < _slider->value_min)
    {
      if (_slider->wrap_enabled)
      {
        prev = _slider->value_max;
      }
      else
      {
        prev = _slider->value_min;
        if (*_slider->value == _slider->value_min)
        {
          astra_slider_hit_limit = true;
          astra_spring_kick(&astra_selector.x_wobble, -180.0f);
          return;
        }
      }
    }
    *_slider->value = (int16_t)prev;
    if (_slider->change_function != NULL) _slider->change_function();
    return;
  }

  if (astra_selector.selected_item->type == user_item && astra_to_user_item(astra_selector.selected_item)->in_user_item)
    return;

  astra_refresh_list_value = true;

  astra_list_item_t *parent = astra_selector.selected_item->parent;
  if (parent == NULL || parent->child_num == 0) return;

  if (astra_selector.selected_index == 0)
  {
    astra_selector.selected_index = (uint8_t)(parent->child_num - 1U);
    astra_selector.selected_item = parent->child_list_item[astra_selector.selected_index];
    return;
  }

  astra_selector.selected_item = parent->child_list_item[--astra_selector.selected_index];
}

bool astra_exit_animation_finished = true;

void astra_selector_jump_to_selected_item(void)
{
  if (!in_astra || astra_selector.selected_item == NULL || !astra_exit_animation_finished) return;

  if (astra_selector.selected_item->type == user_item)
  {
    astra_user_item_t *_user = astra_to_user_item(astra_selector.selected_item);
    if (_user->in_user_item) return;
    astra_exit_animation_finished = false;
    _user->entering_user_item = true;
    _user->exiting_user_item = false;
    _user->user_item_inited = false;
    _user->user_item_looping = false;
    return;
  }

  if (astra_selector.selected_item->type == switch_item)
  {
    astra_switch_item_t *_sw = astra_to_switch_item(astra_selector.selected_item);
    *_sw->value = !(*_sw->value);
    if (_sw->exit_function != NULL) _sw->exit_function();
    return;
  }

  if (astra_selector.selected_item->type == button_item)
  {
    astra_button_item_t *_btn = astra_to_button_item(astra_selector.selected_item);
    if (_btn->exit_function != NULL) _btn->exit_function();
    return;
  }

  if (astra_selector.selected_item->type == slider_item)
  {
    astra_slider_item_t *_slider = astra_to_slider_item(astra_selector.selected_item);
    slider_last_dir = 0;
    if (!_slider->is_confirmed)
    {
      _slider->is_confirmed = true;
      _slider->value_backup = *_slider->value;
      return;
    }
    _slider->is_confirmed = false;
    if (_slider->exit_function != NULL) _slider->exit_function();
    return;
  }

  if (astra_selector.selected_item->child_num == 0) return;

  astra_refresh_list_value = true;

  for (uint8_t i = 0; i < astra_selector.selected_item->child_num; i++)
    astra_selector.selected_item->child_list_item[i]->y_list_item = (float)LIST_INFO_BAR_HEIGHT;

  astra_selector.selected_index = 0;
  astra_selector.selected_item = astra_selector.selected_item->child_list_item[0];
  astra_camera.y_camera_trg = 0.0f;
}

void astra_selector_exit_current_item(void)
{
  if (!in_astra || astra_selector.selected_item == NULL || !astra_exit_animation_finished) return;

  if (astra_selector.selected_item->type == slider_item && astra_to_slider_item(astra_selector.selected_item)->is_confirmed)
  {
    astra_slider_item_t *_slider = astra_to_slider_item(astra_selector.selected_item);
    _slider->is_confirmed = false;
    *_slider->value = _slider->value_backup;
    if (_slider->cancel_function != NULL)
      _slider->cancel_function();
    else if (_slider->change_function != NULL)
      _slider->change_function();
    astra_push_info_bar("Canceled", 900);
    return;
  }

  if (astra_selector.selected_item->type == user_item && astra_to_user_item(astra_selector.selected_item)->in_user_item)
  {
    astra_exit_animation_finished = false;
    astra_user_item_t *_user = astra_to_user_item(astra_selector.selected_item);
    _user->entering_user_item = false;
    _user->exiting_user_item = true;
    _user->user_item_inited = false;
    _user->user_item_looping = false;
    return;
  }

  astra_refresh_list_value = true;

  if (astra_selector.selected_item->parent == NULL || astra_selector.selected_item->parent->layer == 0)
  {
    if (ALLOW_EXIT_ASTRA_UI_BY_USER) in_astra = false;
    return;
  }

  astra_list_item_t *grandparent = astra_selector.selected_item->parent->parent;
  if (grandparent == NULL) return;

  for (uint8_t i = 0; i < grandparent->child_num; i++)
    grandparent->child_list_item[i]->y_list_item = (float)LIST_INFO_BAR_HEIGHT;

  uint8_t _temp_index = 0;
  for (uint8_t i = 0; i < grandparent->child_num; i++)
  {
    if (grandparent->child_list_item[i] == astra_selector.selected_item->parent)
    {
      _temp_index = i;
      break;
    }
  }
  astra_selector.selected_index = _temp_index;
  astra_selector.selected_item = astra_selector.selected_item->parent;

  /* Pre-compute target camera offset so returning to lower rows does not bounce via y=0. */
  astra_set_font(u8g2_font_my_chinese);
  const int16_t baseline_offset = (SELECTOR_HEIGHT + oled_get_str_height()) / 2;
  const float sel_y = astra_selector.selected_item->y_list_item_trg - (float)baseline_offset;
  float cam_y = 0.0f;
  if (sel_y + SELECTOR_HEIGHT > (float)(SCREEN_HEIGHT - 4))
    cam_y = (float)(SCREEN_HEIGHT - 4) - sel_y - (float)SELECTOR_HEIGHT;
  if (cam_y > 0.0f) cam_y = 0.0f;
  astra_camera.y_camera_trg = cam_y;
  astra_camera.y_camera = cam_y;
}

void astra_selector_go_root(void)
{
  if (!in_astra || astra_selector.selected_item == NULL || !astra_exit_animation_finished) return;

  if (astra_selector.selected_item->type == slider_item && astra_to_slider_item(astra_selector.selected_item)->is_confirmed)
  {
    astra_slider_item_t *_slider = astra_to_slider_item(astra_selector.selected_item);
    _slider->is_confirmed = false;
    *_slider->value = _slider->value_backup;
    if (_slider->cancel_function != NULL) _slider->cancel_function();
  }

  if (astra_selector.selected_item->type == user_item && astra_to_user_item(astra_selector.selected_item)->in_user_item)
  {
    astra_user_item_t *_user = astra_to_user_item(astra_selector.selected_item);
    if (_user->exit_function != NULL) _user->exit_function();
    _user->in_user_item = false;
    _user->entering_user_item = false;
    _user->exiting_user_item = false;
    _user->user_item_inited = false;
    _user->user_item_looping = false;
  }

  astra_list_item_t *root = astra_get_root_list();
  if (root == NULL || root->child_num == 0) return;

  if (astra_selector.selected_item->parent == root)
  {
    /* Already at root: jump cleanly into Standby Dashboard on long-press USER. */
    if (ALLOW_EXIT_ASTRA_UI_BY_USER) in_astra = false;
    return;
  }

  astra_refresh_list_value = true;
  for (uint8_t i = 0; i < root->child_num; i++)
    root->child_list_item[i]->y_list_item = (float)LIST_INFO_BAR_HEIGHT;

  astra_selector.selected_index = 0;
  astra_selector.selected_item = root->child_list_item[0];
  astra_camera.y_camera_trg = 0.0f;
  astra_camera.y_camera = 0.0f;
  astra_push_info_bar("Home", 800);
}

bool astra_push_item_to_list(astra_list_item_t *_parent, astra_list_item_t *_child)
{
  if (_parent == NULL || _child == NULL) return false;
  if (_parent->child_num >= MAX_LIST_CHILD_NUM) return false;
  if (_parent->layer >= MAX_LIST_LAYER) return false;

  _child->layer = (uint8_t)(_parent->layer + 1U);
  _child->child_num = 0;
  _child->parent = _parent;

  astra_set_font(u8g2_font_my_chinese);
  const int16_t baseline_offset = (SELECTOR_HEIGHT + oled_get_str_height()) / 2;
  if (_parent->child_num == 0)
    _child->y_list_item_trg = (float)(LIST_FONT_TOP_MARGIN + baseline_offset);
  else
    _child->y_list_item_trg = _parent->child_list_item[_parent->child_num - 1U]->y_list_item_trg + LIST_ITEM_SPACING;

  const bool is_first_root_item = (_parent->layer == 0 && _parent->child_num == 0);
  _parent->child_list_item[_parent->child_num++] = _child;

  if (is_first_root_item)
  {
    astra_bind_item_to_selector(_child);
    astra_bind_selector_to_camera(&astra_selector);
  }

  return true;
}

astra_camera_t astra_camera = {0, 0, 0, 0, NULL};

void astra_bind_selector_to_camera(astra_selector_t *_selector)
{
  if (_selector == NULL) return;
  astra_camera.selector = _selector;
}
