//
// Created by forpaindream on 25-1-20.
// Ported and dt-normalized for silky 60 FPS animation on STM32C542CCU6.
//

#include "astra_ui_core.h"
#include "astra_ui_drawer.h"

#include <math.h>
#include <stddef.h>

bool in_astra = false;

static float frame_dt_scale = 1.0f;
static float frame_dt_sec = 0.016f;
static bool any_animating = false;

void astra_set_frame_dt(uint32_t dt_ms)
{
  if (dt_ms < 4U) dt_ms = 4U;
  if (dt_ms > 48U) dt_ms = 48U;
  frame_dt_scale = (float)dt_ms / 16.0f;
  frame_dt_sec = (float)dt_ms * 0.001f;
  any_animating = false;
}

float astra_frame_dt_sec(void)
{
  return frame_dt_sec;
}

void astra_mark_animating(void)
{
  any_animating = true;
}

bool astra_is_animating(void)
{
  return any_animating || !astra_exit_animation_finished
         || astra_info_bar.is_running || astra_pop_up.is_running
         || astra_dialog.open || astra_dialog.closing
         || astra_is_editing_slider();
}

void ad_astra(void)
{
  if (in_astra) return;
  in_astra = true;
  astra_init_list();
  astra_push_info_bar("Astra UI Lite", 1400);
}

bool astra_is_in_user_item(void)
{
  return astra_selector.selected_item != NULL
         && astra_selector.selected_item->type == user_item
         && astra_to_user_item(astra_selector.selected_item)->in_user_item;
}

bool astra_is_editing_slider(void)
{
  return astra_selector.selected_item != NULL
         && astra_selector.selected_item->type == slider_item
         && astra_to_slider_item(astra_selector.selected_item)->is_confirmed;
}

void astra_animation(float *_pos, float _posTrg, float _speed)
{
  if (*_pos != _posTrg)
  {
    const float diff = _posTrg - *_pos;
    if (fabsf(diff) <= 0.5f)
    {
      *_pos = _posTrg;
    }
    else
    {
      float denom = 100.0f - _speed;
      if (denom < 1.2f) denom = 1.2f;
      float factor = frame_dt_scale / denom;
      if (factor > 0.85f) factor = 0.85f;
      *_pos += diff * factor;
      any_animating = true;
    }
  }
}

void astra_refresh_info_bar(void)
{
  astra_animation(&astra_info_bar.y_info_bar, astra_info_bar.y_info_bar_trg, 95.0f);
  astra_animation(&astra_info_bar.w_info_bar, astra_info_bar.w_info_bar_trg, 95.0f);
}

void astra_refresh_pop_up(void)
{
  astra_animation(&astra_pop_up.y_pop_up, astra_pop_up.y_pop_up_trg, 95.0f);
  astra_animation(&astra_pop_up.w_pop_up, astra_pop_up.w_pop_up_trg, 96.0f);
}

void astra_refresh_camera_position(void)
{
  if (astra_camera.selector == NULL || astra_camera.selector->selected_item == NULL) return;

  if (astra_camera.selector->y_selector_trg + SELECTOR_HEIGHT + astra_camera.y_camera_trg > SCREEN_HEIGHT - 4)
    astra_camera.y_camera_trg = (float)(SCREEN_HEIGHT - 4) - astra_camera.selector->y_selector_trg - SELECTOR_HEIGHT;

  if (astra_camera.selector->y_selector_trg + astra_camera.y_camera_trg < LIST_FONT_TOP_MARGIN)
    astra_camera.y_camera_trg = (float)LIST_FONT_TOP_MARGIN - astra_camera.selector->y_selector_trg;

  if (astra_camera.y_camera_trg > 0.0f)
    astra_camera.y_camera_trg = 0.0f;

  astra_animation(&astra_camera.x_camera, astra_camera.x_camera_trg, 95.5f);
  astra_animation(&astra_camera.y_camera, astra_camera.y_camera_trg, 95.5f);
}

void astra_refresh_widget_core_position(void)
{
  astra_refresh_info_bar();
  astra_refresh_pop_up();
  if (astra_dialog.open || astra_dialog.closing)
  {
    if (astra_spring_update(&astra_dialog.y_spring, frame_dt_sec)) any_animating = true;
    if (astra_spring_update(&astra_dialog.btn_spring, frame_dt_sec)) any_animating = true;
    if (astra_dialog.closing && astra_dialog.y_spring.rest)
      astra_dialog.closing = false;
  }
}

void astra_init_list(void)
{
  astra_list_item_t *root = astra_get_root_list();
  if (root == NULL || root->child_num == 0) return;

  for (uint8_t i = 0; i < root->child_num; i++)
    root->child_list_item[i]->y_list_item = (float)LIST_INFO_BAR_HEIGHT;

  astra_selector.selected_index = 0;
  astra_selector.selected_item = root->child_list_item[0];
  astra_selector.y_selector = (float)OLED_HEIGHT;
  astra_selector.y_selector_trg = (float)LIST_FONT_TOP_MARGIN;
  astra_selector.h_selector = (float)OLED_HEIGHT;
  astra_selector.springs_inited = false;
  astra_camera.x_camera = 0.0f;
  astra_camera.x_camera_trg = 0.0f;
  astra_camera.y_camera = 0.0f;
  astra_camera.y_camera_trg = 0.0f;
  astra_refresh_list_value = true;
}

void astra_init_core(void)
{
  astra_list_item_t *root = astra_get_root_list();
  astra_init_list();
  if (root != NULL && root->child_num > 0)
    astra_bind_item_to_selector(root->child_list_item[0]);
  astra_bind_selector_to_camera(astra_get_selector());
}

void astra_refresh_list_item_position(void)
{
  if (astra_selector.selected_item == NULL || astra_selector.selected_item->parent == NULL) return;
  astra_list_item_t *parent = astra_selector.selected_item->parent;
  for (uint8_t i = 0; i < parent->child_num; i++)
    astra_animation(&parent->child_list_item[i]->y_list_item, parent->child_list_item[i]->y_list_item_trg, 94.0f);
}

void astra_refresh_selector_position(void)
{
  if (astra_selector.selected_item == NULL) return;
  astra_set_font(u8g2_font_my_chinese);

  const int16_t baseline_offset = (SELECTOR_HEIGHT + oled_get_str_height()) / 2;
  astra_selector.y_selector_trg = astra_selector.selected_item->y_list_item_trg - (float)baseline_offset;

  if (astra_selector.selected_item->type == slider_item)
  {
    astra_selector.w_selector_trg = (float)(OLED_WIDTH - LIST_ITEM_LEFT_MARGIN - 16);
  }
  else if (astra_selector.selected_item->type == switch_item)
  {
    /* Stop cleanly before the right-side 30x14 capsule switch (x=194, color col 24 = x 192)
     * so the switch keeps its un-inverted MINT (ON) / SLATE (OFF) visual identity even when focused. */
    int16_t w = 16 + oled_get_UTF8_width(astra_selector.selected_item->content) + 6;
    const int16_t max_w = 192 - LIST_ITEM_LEFT_MARGIN - 10;
    if (w > max_w) w = max_w;
    astra_selector.w_selector_trg = (float)w;
  }
  else
  {
    int16_t w = 16 + oled_get_UTF8_width(astra_selector.selected_item->content) + 6;
    int16_t max_w = OLED_WIDTH - LIST_ITEM_LEFT_MARGIN - 24;
    if (astra_selector.selected_item->badge != NULL && astra_selector.selected_item->badge[0] != '\0')
    {
      const int16_t right_edge = (int16_t)(OLED_WIDTH - LIST_ITEM_RIGHT_MARGIN + 2);
      const int16_t chevron_pad = (astra_selector.selected_item->type == list_item) ? 9 : 0;
      const int16_t badge_x = (int16_t)(right_edge - oled_get_str_width(astra_selector.selected_item->badge) - chevron_pad);
      const int16_t safe_w = (int16_t)(badge_x - LIST_ITEM_LEFT_MARGIN - 10);
      if (safe_w > 32 && safe_w < max_w) max_w = safe_w;
    }
    if (w > max_w) w = max_w;
    astra_selector.w_selector_trg = (float)w;
  }

  astra_selector.h_selector_trg = (float)SELECTOR_HEIGHT;
  if (!astra_selector.springs_inited)
  {
    astra_spring_init(&astra_selector.y_lead, ASTRA_MOTION_SNAPPY, astra_selector.y_selector, 1.0f);
    astra_spring_init(&astra_selector.y_trail, ASTRA_MOTION_FOLLOW, astra_selector.y_selector, 1.0f);
    astra_spring_init(&astra_selector.w_spring, ASTRA_MOTION_SNAPPY, astra_selector.w_selector_trg, 1.0f);
    astra_spring_init(&astra_selector.x_wobble, ASTRA_MOTION_WOBBLE, 0.0f, 1.0f);
    astra_selector.springs_inited = true;
  }
  astra_spring_set(&astra_selector.y_lead, astra_selector.y_selector_trg);
  astra_spring_set(&astra_selector.y_trail, astra_selector.y_selector_trg);
  astra_spring_set(&astra_selector.w_spring, astra_selector.w_selector_trg);
  astra_spring_set(&astra_selector.x_wobble, 0.0f);

  if (astra_spring_update(&astra_selector.y_lead, frame_dt_sec)) any_animating = true;
  if (astra_spring_update(&astra_selector.y_trail, frame_dt_sec)) any_animating = true;
  if (astra_spring_update(&astra_selector.w_spring, frame_dt_sec)) any_animating = true;
  if (astra_spring_update(&astra_selector.x_wobble, frame_dt_sec)) any_animating = true;

  astra_selector.y_selector = astra_selector.y_lead.value;
  astra_selector.w_selector = astra_selector.w_spring.value;
  astra_animation(&astra_selector.h_selector, astra_selector.h_selector_trg, 95.5f);
}

void astra_refresh_main_core_position(void)
{
  astra_refresh_list_item_position();
}

void astra_ui_widget_core(void)
{
  astra_refresh_widget_core_position();
  astra_draw_widget();
}

void astra_ui_main_core(void)
{
  if (!in_astra || astra_selector.selected_item == NULL) return;

  /* Transition into user_item at curtain peak (status == 1) */
  if (astra_selector.selected_item->type == user_item
      && !astra_to_user_item(astra_selector.selected_item)->in_user_item)
  {
    astra_user_item_t *_user = astra_to_user_item(astra_selector.selected_item);
    if (_user->entering_user_item && astra_exit_animation_status == 1)
    {
      if (_user->init_function != NULL) _user->init_function();
      _user->in_user_item = true;
      _user->entering_user_item = false;
      _user->user_item_inited = true;
    }
  }

  /* Render either active user_item or the Astra Lite menu list */
  if (astra_selector.selected_item->type == user_item
      && astra_to_user_item(astra_selector.selected_item)->in_user_item)
  {
    astra_user_item_t *_user = astra_to_user_item(astra_selector.selected_item);
    if (_user->loop_function != NULL)
    {
      _user->user_item_looping = true;
      _user->loop_function();
    }

    if (_user->exiting_user_item && astra_exit_animation_status == 1)
    {
      if (_user->exit_function != NULL) _user->exit_function();
      _user->in_user_item = false;
      _user->exiting_user_item = false;
      _user->user_item_looping = false;
      astra_refresh_list_value = true;
    }
  }
  else
  {
    astra_refresh_main_core_position();
    astra_refresh_selector_position();
    astra_refresh_camera_position();
    astra_draw_list();
  }

  /* Curtain transition mask drawn over background content */
  if (!astra_exit_animation_finished)
    astra_draw_exit_animation();
}
