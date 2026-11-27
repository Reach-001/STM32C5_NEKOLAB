//
// Created by forpaindream on 25-1-20.
// Ported and scaled for 240x135 ST7789V TFT.
//

#include "astra_ui_drawer.h"
#include "astra_ui_core.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

uint8_t astra_exit_animation_status = 0;

static float scrollbar_y = (float)(LIST_INFO_BAR_HEIGHT + 5);

void astra_draw_exit_animation(void)
{
  /*
   * Curtain transition stages (authentic Astra Lite):
   * 0: Curtain drops from top with hourglass + checkerboard edge
   * 1: Full screen covered -> core swaps list <-> user_item
   * 2: Curtain lifts back up revealing new view
   * 0: Finished
   */
  static float _temp_h = -10.0f;
  static float _temp_h_trg = (float)(OLED_HEIGHT + 10);

  const int16_t h_cur = (int16_t)lroundf(_temp_h);

  if (h_cur > 0)
  {
    oled_set_draw_color(0);
    oled_draw_box(0, 0, OLED_WIDTH, h_cur);
    astra_driver_set_accent(0, 0, OLED_WIDTH, h_cur, ASTRA_TONE_NEUTRAL);
  }
  oled_set_draw_color(1);

  /* Centered pixel-art hourglass inside the falling curtain (2x crisp scale on 240x135). */
  const int16_t _x_hg = OLED_WIDTH / 2 - 13;
  const int16_t _y_hg = h_cur - OLED_HEIGHT / 2 - 22;
  if (_y_hg + 44 >= 0 && _y_hg < OLED_HEIGHT)
  {
    astra_driver_set_accent(_x_hg - 2, _y_hg, 30, 46, ASTRA_TONE_AMBER);
    /* Top cap */
    oled_draw_box(_x_hg, _y_hg + 4, 26, 6);
    oled_set_draw_color(0);
    oled_draw_box(_x_hg + 4, _y_hg + 6, 18, 2);
    oled_set_draw_color(1);

    /* Upper sides */
    oled_draw_box(_x_hg + 2, _y_hg + 8, 2, 10);
    oled_draw_box(_x_hg + 22, _y_hg + 8, 2, 10);

    /* Upper funnel */
    for (int16_t i = 0; i < 5; ++i)
    {
      const int16_t cy = (int16_t)(_y_hg + 16 + i * 2);
      const int16_t lx = (int16_t)((i < 3) ? (_x_hg + 2 + i * 2) : (_x_hg + 8));
      const int16_t rx = (int16_t)((i < 3) ? (_x_hg + 20 - i * 2) : (_x_hg + 14));
      oled_draw_box(lx, cy, 4, 2);
      oled_draw_box(rx, cy, 4, 2);
    }

    /* Lower funnel */
    for (int16_t i = 0; i < 3; ++i)
    {
      const int16_t cy = (int16_t)(_y_hg + 26 + i * 2);
      oled_draw_box((int16_t)(_x_hg + 6 - i * 2), cy, 4, 2);
      oled_draw_box((int16_t)(_x_hg + 16 + i * 2), cy, 4, 2);
    }

    /* Lower sides */
    oled_draw_box(_x_hg + 2, _y_hg + 32, 2, 6);
    oled_draw_box(_x_hg + 22, _y_hg + 32, 2, 6);

    /* Bottom cap */
    oled_draw_box(_x_hg, _y_hg + 38, 26, 6);
    oled_set_draw_color(0);
    oled_draw_box(_x_hg + 4, _y_hg + 40, 18, 2);
    oled_set_draw_color(1);

    /* Sand particles */
    static const uint8_t pts[][2] = {
      {5, 7}, {7, 7}, {6, 8}, {6, 10}, {6, 14}, {6, 16},
      {5, 17}, {7, 17}, {4, 18}, {6, 18}, {8, 18}
    };
    for (unsigned i = 0; i < sizeof(pts) / sizeof(pts[0]); ++i)
      oled_draw_box((int16_t)(_x_hg + pts[i][0] * 2), (int16_t)(_y_hg + pts[i][1] * 2), 2, 2);
  }

  /* Bottom solid edge of curtain */
  if (h_cur + 3 >= 0)
  {
    astra_driver_set_accent(0, (int16_t)(h_cur - 6), OLED_WIDTH, 11, ASTRA_TONE_BLUE);
    for (int16_t i = 0; i <= 3; ++i)
      oled_draw_H_line(0, (int16_t)(h_cur + i), OLED_WIDTH);
  }

  /* Checkerboard dither band above curtain edge */
  for (int16_t j = (int16_t)(h_cur - 5); j <= h_cur - 1; ++j)
  {
    if (j < 0 || j >= OLED_HEIGHT) continue;
    const int16_t start = ((j & 1) == 0) ? 1 : 0;
    for (int16_t i = start; i < OLED_WIDTH; i += 2)
      oled_draw_pixel(i, j);
  }

  astra_animation(&_temp_h, _temp_h_trg, 97.4f);

  if (astra_exit_animation_status == 0 && _temp_h == _temp_h_trg && _temp_h == (float)(OLED_HEIGHT + 10))
  {
    astra_exit_animation_status = 1;
    return;
  }

  if (astra_exit_animation_status == 1)
  {
    _temp_h_trg = -10.0f;
    astra_exit_animation_status = 2;
    return;
  }

  if (astra_exit_animation_status == 2 && _temp_h == _temp_h_trg && _temp_h == -10.0f)
  {
    astra_exit_animation_finished = true;
    astra_exit_animation_status = 0;
    _temp_h = -10.0f;
    _temp_h_trg = (float)(OLED_HEIGHT + 10);
  }
}

void astra_draw_info_bar(void)
{
  if (!astra_info_bar.is_running) return;

  if (astra_info_bar.y_info_bar == astra_info_bar.y_info_bar_trg)
  {
    if (astra_info_bar.y_info_bar_trg == 0.0f)
    {
      if (!astra_info_bar.arrived)
      {
        astra_info_bar.arrived = true;
        astra_info_bar.time_start = get_ticks();
      }
      astra_info_bar.time = get_ticks();
    }
    else
    {
      astra_info_bar.is_running = false;
      return;
    }
  }

  if (astra_info_bar.arrived && (uint32_t)(astra_info_bar.time - astra_info_bar.time_start) >= astra_info_bar.span)
  {
    astra_info_bar.y_info_bar_trg = -(INFO_BAR_HEIGHT + 12);
  }

  const int16_t w = (int16_t)lroundf(astra_info_bar.w_info_bar);
  const int16_t y = (int16_t)lroundf(astra_info_bar.y_info_bar);
  const int16_t x = (int16_t)(OLED_WIDTH / 2 - w / 2);
  const int16_t y1 = (int16_t)(y - 4);
  const int16_t y2 = (int16_t)(y + INFO_BAR_HEIGHT);

  astra_set_font(u8g2_font_my_chinese);
  astra_driver_set_accent((int16_t)(x - 4), 0, (int16_t)(w + 12), (int16_t)(y2 + 8), ASTRA_TONE_MINT);

  /* Clean dark halo mask (no harsh white shadow on dark TFT) */
  oled_set_draw_color(0);
  oled_draw_R_box((int16_t)(x - 3), y1, (int16_t)(w + 6), INFO_BAR_HEIGHT + 7, 5);

  /* Crisp rounded-bottom pill */
  oled_set_draw_color(1);
  oled_draw_R_box(x, y1, w, INFO_BAR_HEIGHT + 4, 4);

  /* Inner bottom bevel line & corner accents */
  oled_set_draw_color(0);
  oled_draw_H_line((int16_t)(x + 3), (int16_t)(y2 - 2), (int16_t)(w - 6));
  oled_draw_pixel((int16_t)(x + 2), (int16_t)(y2 - 3));
  oled_draw_pixel((int16_t)(x + w - 3), (int16_t)(y2 - 3));

  /* Centered text */
  const int16_t tw = oled_get_UTF8_width(astra_info_bar.content);
  const int16_t tx = (int16_t)(x + (w - tw) / 2);
  const int16_t ty = (int16_t)(y + (INFO_BAR_HEIGHT - 3 + oled_get_str_height()) / 2);
  oled_draw_UTF8(tx, ty, astra_info_bar.content);
  oled_set_draw_color(1);
}

void astra_draw_pop_up(void)
{
  if (!astra_pop_up.is_running) return;

  if (astra_pop_up.y_pop_up == astra_pop_up.y_pop_up_trg)
  {
    if (astra_pop_up.y_pop_up_trg > 0.0f)
    {
      if (!astra_pop_up.arrived)
      {
        astra_pop_up.arrived = true;
        astra_pop_up.time_start = get_ticks();
      }
      astra_pop_up.time = get_ticks();
    }
    else
    {
      astra_pop_up.is_running = false;
      return;
    }
  }

  if (astra_pop_up.arrived && (uint32_t)(astra_pop_up.time - astra_pop_up.time_start) >= astra_pop_up.span)
  {
    astra_pop_up.y_pop_up_trg = -(POP_UP_HEIGHT + 12);
  }

  const int16_t w = (int16_t)lroundf(astra_pop_up.w_pop_up);
  const int16_t y = (int16_t)lroundf(astra_pop_up.y_pop_up);
  const int16_t x = (int16_t)(OLED_WIDTH / 2 - w / 2);
  const int16_t y2 = (int16_t)(y + POP_UP_HEIGHT);

  astra_set_font(u8g2_font_my_chinese);
  astra_driver_set_accent((int16_t)(x - 6), (int16_t)(y - 4), (int16_t)(w + 16), POP_UP_HEIGHT + 10, ASTRA_TONE_AMBER);

  /* Clean dark halo mask */
  oled_set_draw_color(0);
  oled_draw_R_box((int16_t)(x - 5), (int16_t)(y - 3), (int16_t)(w + 10), POP_UP_HEIGHT + 6, 6);

  /* Crisp rounded popup card */
  oled_set_draw_color(1);
  oled_draw_R_box((int16_t)(x - 2), y, (int16_t)(w + 4), POP_UP_HEIGHT, 4);

  /* Inner bottom bevel line & corner accents */
  oled_set_draw_color(0);
  oled_draw_H_line((int16_t)(x + 1), (int16_t)(y2 - 3), (int16_t)(w - 2));
  oled_draw_pixel(x, (int16_t)(y2 - 4));
  oled_draw_pixel((int16_t)(x + w - 1), (int16_t)(y2 - 4));

  /* Centered text */
  const int16_t tw = oled_get_UTF8_width(astra_pop_up.content);
  const int16_t tx = (int16_t)(x + (w - tw) / 2);
  const int16_t ty = (int16_t)(y + (POP_UP_HEIGHT - 3 + oled_get_str_height()) / 2);
  oled_draw_UTF8(tx, ty, astra_pop_up.content);
  oled_set_draw_color(1);
}

void astra_draw_dialog(void)
{
  if (!astra_dialog.open && !astra_dialog.closing) return;

  /* 8px-column aligned card (cols 2..27 -> x=16..223) for zero accent bleed */
  const int16_t cw = 208;
  const int16_t ch = 88;
  const int16_t cx = 16;
  const int16_t cy = (int16_t)lroundf(astra_dialog.y_spring.value);
  if (cy >= OLED_HEIGHT + 8) return;

  /* Clean dark halo mask + crisp double-bevel dark card (no harsh bright shadow) */
  oled_set_draw_color(0);
  oled_draw_R_box((int16_t)(cx - 4), (int16_t)(cy - 4), (int16_t)(cw + 8), (int16_t)(ch + 8), 7);

  /* Card header (AMBER) & body (NEUTRAL) aligned to 8px cols */
  astra_driver_set_accent(cx, (int16_t)(cy - 2), cw, 28, ASTRA_TONE_AMBER);
  astra_driver_set_accent(cx, (int16_t)(cy + 26), cw, 30, ASTRA_TONE_NEUTRAL);
  oled_set_draw_color(1);
  oled_draw_R_frame(cx, cy, cw, ch, 5);
  oled_draw_R_frame((int16_t)(cx + 1), (int16_t)(cy + 1), (int16_t)(cw - 2), (int16_t)(ch - 2), 4);
  oled_draw_H_line((int16_t)(cx + 6), (int16_t)(cy + 24), (int16_t)(cw - 12));

  /* Title */
  astra_set_font(ASTRA_FONT_TITLE);
  const int16_t tw = oled_get_UTF8_width(astra_dialog.title);
  oled_draw_UTF8((int16_t)(cx + (cw - tw) / 2), (int16_t)(cy + 19), astra_dialog.title);

  /* Body message */
  astra_set_font(u8g2_font_my_chinese);
  const int16_t mw = oled_get_UTF8_width(astra_dialog.message);
  oled_draw_UTF8((int16_t)(cx + (cw - mw) / 2), (int16_t)(cy + 46), astra_dialog.message);

  /* Two 8px-aligned buttons: left Cancel (x=24..111, BLUE) & right Confirm (x=128..215, ROSE) */
  const int16_t bw = 88;
  const int16_t bh = 22;
  const int16_t bx0 = 24;
  const int16_t bx1 = 128;
  const int16_t by = (int16_t)(cy + ch - bh - 7);

  astra_driver_set_accent(bx0, (int16_t)(by - 2), bw, (int16_t)(bh + 4), ASTRA_TONE_BLUE);
  astra_driver_set_accent(bx1, (int16_t)(by - 2), bw, (int16_t)(bh + 4), ASTRA_TONE_ROSE);

  oled_set_draw_color(1);
  oled_draw_R_frame(bx0, by, bw, bh, 4);
  oled_draw_R_frame(bx1, by, bw, bh, 4);

  /* Button labels */
  const int16_t ltw = oled_get_UTF8_width(astra_dialog.btn_left);
  const int16_t rtw = oled_get_UTF8_width(astra_dialog.btn_right);
  const int16_t bty = (int16_t)(by + (bh + oled_get_str_height()) / 2);
  oled_draw_UTF8((int16_t)(bx0 + (bw - ltw) / 2), bty, astra_dialog.btn_left);
  oled_draw_UTF8((int16_t)(bx1 + (bw - rtw) / 2), bty, astra_dialog.btn_right);

  /* Spring-sliding XOR inverted button cursor */
  float p = astra_dialog.btn_spring.value;
  if (p < -0.08f) p = -0.08f;
  if (p > 1.08f) p = 1.08f;
  const int16_t cur_x = (int16_t)lroundf((float)bx0 + p * (float)(bx1 - bx0));
  oled_set_draw_color(2);
  oled_draw_R_box((int16_t)(cur_x + 1), (int16_t)(by + 1), (int16_t)(bw - 2), (int16_t)(bh - 2), 3);
  oled_set_draw_color(1);
}

void astra_draw_list_appearance(void)
{
  if (astra_selector.selected_item == NULL || astra_selector.selected_item->parent == NULL) return;
  astra_list_item_t *parent = astra_selector.selected_item->parent;
  const uint8_t count = parent->child_num;
  if (count == 0) return;

  /* Top header bar: title (with '<' back indicator in submenus) + right index / EDIT pill + divider */
  const astra_tone_t header_tone = (parent->layer == 0) ? ASTRA_TONE_BLUE : astra_selector.selected_item->tone;
  oled_set_draw_color(0);
  oled_draw_box(0, 0, OLED_WIDTH, LIST_INFO_BAR_HEIGHT);
  astra_driver_set_accent(0, 0, OLED_WIDTH, LIST_INFO_BAR_HEIGHT, header_tone);
  oled_set_draw_color(1);
  astra_set_font(ASTRA_FONT_TITLE);
  if (parent->layer > 0)
  {
    char title_buf[32];
    snprintf(title_buf, sizeof(title_buf), "< %s", parent->content != NULL ? parent->content : "");
    oled_draw_UTF8(LIST_ITEM_LEFT_MARGIN, 18, title_buf);
  }
  else
  {
    oled_draw_UTF8(LIST_ITEM_LEFT_MARGIN, 18, parent->content != NULL ? parent->content : "STM32C5");
  }

  /* Right-side header status: EDIT badge when adjusting a slider, else item index (e.g. 2/4) */
  astra_set_font(u8g2_font_my_chinese);
  if (astra_is_editing_slider())
  {
    const char *tag = "EDIT";
    const int16_t tw = oled_get_UTF8_width(tag);
    const int16_t rx = (int16_t)(OLED_WIDTH - tw - 10);
    astra_driver_set_accent((int16_t)(rx - 2), 0, (int16_t)(tw + 10), LIST_INFO_BAR_HEIGHT - 2, ASTRA_TONE_AMBER);
    oled_draw_R_box(rx, 3, (int16_t)(tw + 6), 16, 2);
    oled_set_draw_color(0);
    oled_draw_UTF8((int16_t)(rx + 3), 16, tag);
    oled_set_draw_color(1);
  }
  else
  {
    static astra_roll_t header_roll;
    static astra_list_item_t *last_parent;
    static uint8_t last_idx;
    char idx_buf[12];
    snprintf(idx_buf, sizeof(idx_buf), "%u/%u", (unsigned)(astra_selector.selected_index + 1U), (unsigned)count);
    if (last_parent != parent || !header_roll.inited)
    {
      astra_roll_reset(&header_roll, idx_buf);
      last_parent = parent;
      last_idx = astra_selector.selected_index;
    }
    else if (last_idx != astra_selector.selected_index)
    {
      int8_t dir = (astra_selector.selected_index > last_idx) ? 1 : -1;
      if (last_idx == count - 1U && astra_selector.selected_index == 0U) dir = 1;
      else if (last_idx == 0U && astra_selector.selected_index == count - 1U) dir = -1;
      astra_roll_set(&header_roll, idx_buf, dir);
      last_idx = astra_selector.selected_index;
    }
    if (astra_roll_update(&header_roll, astra_frame_dt_sec())) astra_mark_animating();

    const int16_t iw = oled_get_UTF8_width(idx_buf);
    const int16_t ix = (int16_t)(OLED_WIDTH - iw - 6);
    astra_driver_set_accent((int16_t)(ix - 2), 0, (int16_t)(iw + 8), LIST_INFO_BAR_HEIGHT - 2, ASTRA_TONE_SLATE);
    astra_roll_draw_right(&header_roll, (int16_t)(OLED_WIDTH - 6), 17, 0, 0, OLED_WIDTH, LIST_INFO_BAR_HEIGHT - 2);
    u8g2_SetMaxClipWindow(&astra_u8g2);
  }
  oled_draw_H_line(0, (int16_t)(LIST_INFO_BAR_HEIGHT - 2), OLED_WIDTH);

  /* Right-side scrollbar below the header bar */
  const int16_t bar_top = LIST_INFO_BAR_HEIGHT;
  const int16_t bar_h = (int16_t)(OLED_HEIGHT - bar_top);
  astra_driver_set_accent(OLED_WIDTH - 8, bar_top, 8, bar_h, ASTRA_TONE_SLATE);
  oled_draw_V_line(OLED_WIDTH - 5, bar_top, bar_h);
  oled_draw_V_line(OLED_WIDTH - 1, bar_top, bar_h);

  /* Smoothly animated scrollbar thumb */
  const float track_top = (float)(bar_top + 5);
  const float track_h = (float)(bar_h - 10);
  const float part_h = track_h / (float)count;
  const float thumb_y_trg = track_top + (float)astra_selector.selected_index * part_h;
  astra_animation(&scrollbar_y, thumb_y_trg, 95.0f);

  int16_t thumb_h = (int16_t)ceilf(part_h);
  if (thumb_h < 6) thumb_h = 6;
  int16_t thumb_y = (int16_t)lroundf(scrollbar_y);
  if (thumb_y < bar_top + 5) thumb_y = (int16_t)(bar_top + 5);
  if (thumb_y + thumb_h > OLED_HEIGHT - 5) thumb_y = (int16_t)(OLED_HEIGHT - 5 - thumb_h);

  oled_draw_box(OLED_WIDTH - 4, thumb_y, 3, thumb_h);

  /* Center grip lines inside thumb */
  const int16_t grip_y = (int16_t)(thumb_y + thumb_h / 2);
  oled_set_draw_color(0);
  oled_draw_H_line(OLED_WIDTH - 4, grip_y, 3);
  if (thumb_h >= 12)
  {
    oled_draw_H_line(OLED_WIDTH - 4, (int16_t)(grip_y - 2), 3);
    oled_draw_H_line(OLED_WIDTH - 4, (int16_t)(grip_y + 2), 3);
  }

  /* Top and bottom arrow endcaps */
  oled_set_draw_color(1);
  oled_draw_box(OLED_WIDTH - 4, bar_top, 3, 4);
  oled_draw_box(OLED_WIDTH - 4, OLED_HEIGHT - 4, 3, 4);
  oled_set_draw_color(0);
  oled_draw_H_line(OLED_WIDTH - 4, (int16_t)(bar_top + 2), 3);
  oled_draw_pixel(OLED_WIDTH - 3, (int16_t)(bar_top + 1));
  oled_draw_H_line(OLED_WIDTH - 4, OLED_HEIGHT - 3, 3);
  oled_draw_pixel(OLED_WIDTH - 3, OLED_HEIGHT - 2);
  oled_set_draw_color(1);
}

void astra_draw_list_item(void)
{
  if (astra_selector.selected_item == NULL || astra_selector.selected_item->parent == NULL) return;
  astra_list_item_t *parent = astra_selector.selected_item->parent;
  astra_set_font(u8g2_font_my_chinese);
  const int16_t font_h = oled_get_str_height();
  const int16_t baseline_offset = (SELECTOR_HEIGHT + font_h) / 2;

  for (uint8_t i = 0; i < parent->child_num; i++)
  {
    astra_list_item_t *item = parent->child_list_item[i];
    const int16_t wobble_x = (item == astra_selector.selected_item && astra_is_editing_slider())
                               ? (int16_t)lroundf(astra_selector.x_wobble.value)
                               : 0;
    const int16_t x_item = (int16_t)((int16_t)lroundf(astra_camera.x_camera) + LIST_ITEM_LEFT_MARGIN + wobble_x);
    const int16_t y_base = (int16_t)lroundf(item->y_list_item + astra_camera.y_camera);
    const int16_t y_top = (int16_t)(y_base - baseline_offset);
    const int16_t y_mid = (int16_t)(y_top + SELECTOR_HEIGHT / 2);

    if (item->type == switch_item)
    {
      astra_switch_item_t *sw = astra_to_switch_item(item);
      if (sw->init_function != NULL && astra_refresh_list_value)
        sw->init_function();
    }
    else if (item->type == slider_item)
    {
      astra_slider_item_t *sl = astra_to_slider_item(item);
      if (sl->init_function != NULL && astra_refresh_list_value)
        sl->init_function();
    }

    /* Clip items outside visible list viewport */
    if (y_top + SELECTOR_HEIGHT <= LIST_INFO_BAR_HEIGHT || y_top >= SCREEN_HEIGHT)
      continue;

    oled_set_draw_color(1);
    if (item->active_mark)
    {
      /* Active mode indicator: filled circle accent in MINT */
      astra_driver_set_accent(x_item, (int16_t)(y_mid - 5), 12, 10, ASTRA_TONE_MINT);
      oled_draw_box((int16_t)(x_item + 3), (int16_t)(y_mid - 2), 5, 5);
      oled_draw_pixel((int16_t)(x_item + 5), (int16_t)(y_mid - 3));
      oled_draw_pixel((int16_t)(x_item + 5), (int16_t)(y_mid + 3));
    }
    else
    {
      astra_draw_list_icon(item->icon, x_item, y_mid);
    }

    /* Item label */
    astra_set_font(u8g2_font_my_chinese);
    oled_draw_UTF8((int16_t)(x_item + 16), y_base, item->content);

    /* Right-side widget indicator */
    if (item->type == switch_item)
    {
      astra_switch_item_t *sw = astra_to_switch_item(item);
      /* True semicircular 31x15 stadium pill (r=7) with second-order spring knob & velocity stretch:
       * aligned on 8px color-grid boundary (x=194..224 -> cols 24..28) so selector never overwrites MINT/SLATE. */
      const int16_t sx = 194;
      const int16_t r = 7;
      const int16_t w = 31;
      const int16_t lx = (int16_t)(sx + r);
      const int16_t rx = (int16_t)(sx + w - 1 - r);
      const bool on = *(sw->value);
      const float target_p = on ? 1.0f : 0.0f;
      if (!sw->spring_inited)
      {
        astra_spring_init(&sw->knob_spring, ASTRA_MOTION_TOGGLE, target_p, (float)(rx - lx));
        sw->spring_inited = true;
      }
      astra_spring_set(&sw->knob_spring, target_p);
      if (astra_spring_update(&sw->knob_spring, astra_frame_dt_sec())) astra_mark_animating();

      float p = sw->knob_spring.value;
      if (p < -0.08f) p = -0.08f;
      if (p > 1.08f) p = 1.08f;
      const int16_t kx = (int16_t)lroundf((float)lx + p * (float)(rx - lx));
      int16_t stretch = (int16_t)lroundf(fabsf(sw->knob_spring.vel) * 0.25f);
      if (stretch > 2) stretch = 2;
      const bool visual_on = (p >= 0.5f);

      astra_driver_set_accent(192, y_top, (int16_t)(OLED_WIDTH - 192 - 6), SELECTOR_HEIGHT,
                              visual_on ? ASTRA_TONE_MINT : ASTRA_TONE_SLATE);
      if (visual_on)
      {
        oled_set_draw_color(1);
        astra_drv_draw_pill_box(sx, y_mid, w, r);
        oled_set_draw_color(0);
        if (stretch > 0)
          astra_drv_draw_pill_box((int16_t)(kx - 5 - stretch), y_mid, (int16_t)(11 + stretch * 2), 5);
        else
          astra_drv_draw_disc(kx, y_mid, 5);
        if (kx > lx + 5)
        {
          oled_draw_V_line((int16_t)(sx + 8), (int16_t)(y_mid - 3), 7);
          oled_draw_V_line((int16_t)(sx + 9), (int16_t)(y_mid - 3), 7);
        }
        oled_set_draw_color(1);
      }
      else
      {
        oled_set_draw_color(1);
        astra_drv_draw_pill_frame(sx, y_mid, w, r);
        if (stretch > 0)
          astra_drv_draw_pill_box((int16_t)(kx - 4 - stretch), y_mid, (int16_t)(9 + stretch * 2), 4);
        else
          astra_drv_draw_disc(kx, y_mid, 4);
        if (kx < rx - 5)
          oled_draw_circle((int16_t)(rx - 1), y_mid, 3);
      }
    }
    else if (item->type == slider_item)
    {
      astra_slider_item_t *sl = astra_to_slider_item(item);
      char val_str[16];
      if (sl->format_function != NULL)
        sl->format_function(*sl->value, val_str, sizeof(val_str));
      else
        snprintf(val_str, sizeof(val_str), "%d", (int)(*sl->value));

      if (!sl->roll_inited)
      {
        astra_roll_reset(&sl->val_roll, val_str);
        sl->last_val = *sl->value;
        sl->roll_inited = true;
      }
      else if (*sl->value != sl->last_val || strcmp(sl->val_roll.text, val_str) != 0)
      {
        const int8_t dir = (*sl->value >= sl->last_val) ? 1 : -1;
        astra_roll_set(&sl->val_roll, val_str, dir);
        sl->last_val = *sl->value;
      }
      if (astra_roll_update(&sl->val_roll, astra_frame_dt_sec())) astra_mark_animating();

      const int16_t right_x = (int16_t)(OLED_WIDTH - LIST_ITEM_RIGHT_MARGIN + 2 + wobble_x);
      const int16_t vw = oled_get_str_width(val_str);
      const int16_t vx = (int16_t)(right_x - vw);

      if (sl->is_confirmed)
      {
        /* Steady non-blinking inverted amber pill with crisp ◀ / ▶ dial chevrons */
        const int16_t val_right = (int16_t)(right_x - 6);
        const int16_t val_x = (int16_t)(val_right - vw);
        oled_set_draw_color(1);
        /* Left chevron (◀) */
        const int16_t lcx = (int16_t)(val_x - 8);
        oled_draw_pixel(lcx, y_mid);
        oled_draw_V_line((int16_t)(lcx + 1), (int16_t)(y_mid - 1), 3);
        oled_draw_V_line((int16_t)(lcx + 2), (int16_t)(y_mid - 2), 5);
        /* Right chevron (▶) */
        const int16_t rcx = (int16_t)(val_right + 5);
        oled_draw_V_line(rcx, (int16_t)(y_mid - 2), 5);
        oled_draw_V_line((int16_t)(rcx + 1), (int16_t)(y_mid - 1), 3);
        oled_draw_pixel((int16_t)(rcx + 2), y_mid);

        /* Steady inverted pill around the rolling value */
        oled_draw_R_box((int16_t)(val_x - 3), (int16_t)(y_top + 2), (int16_t)(vw + 6), (int16_t)(SELECTOR_HEIGHT - 5), 2);
        oled_set_draw_color(0);
        astra_roll_draw_right(&sl->val_roll, val_right, (int16_t)(y_base - 1), 0, LIST_INFO_BAR_HEIGHT, OLED_WIDTH - 6, OLED_HEIGHT);
        oled_set_draw_color(1);

        /* Continuous numeric slider: draw crisp 2 px bottom progress bar across row */
        if (!sl->wrap_enabled && sl->value_max > sl->value_min)
        {
          const int16_t bar_x = (int16_t)(x_item + 2);
          const int16_t bar_w = (int16_t)(OLED_WIDTH - LIST_ITEM_RIGHT_MARGIN - bar_x + 4 + wobble_x);
          const int16_t bar_y = (int16_t)(y_top + SELECTOR_HEIGHT - 2);
          int32_t span = (int32_t)sl->value_max - (int32_t)sl->value_min;
          int32_t pos = (int32_t)(*sl->value) - (int32_t)sl->value_min;
          if (pos < 0) pos = 0;
          if (pos > span) pos = span;
          int16_t fill_w = (int16_t)((pos * bar_w) / span);
          if (fill_w < 2 && pos > 0) fill_w = 2;
          oled_set_draw_color(0);
          oled_draw_box(bar_x, bar_y, bar_w, 2);
          oled_set_draw_color(1);
          if (fill_w > 0) oled_draw_box(bar_x, bar_y, fill_w, 2);
        }
      }
      else
      {
        if (item->badge_tone != ASTRA_TONE_SLATE)
          astra_driver_set_accent(vx, y_top, (int16_t)(vw + 4), SELECTOR_HEIGHT, item->badge_tone);
        astra_roll_draw_right(&sl->val_roll, right_x, y_base, 0, LIST_INFO_BAR_HEIGHT, OLED_WIDTH - 6, OLED_HEIGHT);
      }
    }
    else
    {
      const bool has_chevron = (item->type == list_item);
      const int16_t right_edge = (int16_t)(OLED_WIDTH - LIST_ITEM_RIGHT_MARGIN + 2);
      if (has_chevron)
      {
        const int16_t cx = (int16_t)(right_edge - 3);
        astra_driver_set_accent((int16_t)(cx - 2), (int16_t)(y_mid - 4), 8, 9, ASTRA_TONE_SLATE);
        oled_draw_pixel((int16_t)(cx - 1), (int16_t)(y_mid - 3));
        oled_draw_pixel(cx, (int16_t)(y_mid - 2));
        oled_draw_pixel((int16_t)(cx + 1), (int16_t)(y_mid - 1));
        oled_draw_pixel((int16_t)(cx + 2), y_mid);
        oled_draw_pixel((int16_t)(cx + 1), (int16_t)(y_mid + 1));
        oled_draw_pixel(cx, (int16_t)(y_mid + 2));
        oled_draw_pixel((int16_t)(cx - 1), (int16_t)(y_mid + 3));
      }
      if (item->badge != NULL && item->badge[0] != '\0')
      {
        /* Small 4-slot odometer cache keyed by item pointer so live numeric badges (e.g. ADC mV) roll smoothly */
        static struct { const astra_list_item_t *owner; astra_roll_t roll; } badge_rolls[4];
        static unsigned badge_rr;
        unsigned slot = 4U;
        for (unsigned k = 0; k < 4U; ++k)
        {
          if (badge_rolls[k].owner == item) { slot = k; break; }
        }
        if (slot == 4U)
        {
          slot = badge_rr++ & 3U;
          badge_rolls[slot].owner = item;
          astra_roll_reset(&badge_rolls[slot].roll, item->badge);
        }
        else if (strcmp(badge_rolls[slot].roll.text, item->badge) != 0)
        {
          const int8_t dir = (strcmp(item->badge, badge_rolls[slot].roll.text) >= 0) ? 1 : -1;
          astra_roll_set(&badge_rolls[slot].roll, item->badge, dir);
        }
        if (astra_roll_update(&badge_rolls[slot].roll, astra_frame_dt_sec())) astra_mark_animating();

        const int16_t badge_right = (int16_t)(right_edge - (has_chevron ? 9 : 0));
        const int16_t bw = oled_get_str_width(item->badge);
        const int16_t bx = (int16_t)(badge_right - bw);
        if (bx > x_item + 16 + oled_get_UTF8_width(item->content))
        {
          astra_driver_set_accent(bx, y_top, (int16_t)(bw + 4), SELECTOR_HEIGHT, item->badge_tone);
          astra_roll_draw_right(&badge_rolls[slot].roll, badge_right, y_base,
                                0, LIST_INFO_BAR_HEIGHT, OLED_WIDTH - 6, OLED_HEIGHT);
        }
      }
    }
  }

  astra_refresh_list_value = false;
}

void astra_draw_list_icon(astra_list_item_icon_t icon, int16_t x, int16_t y)
{
  switch (icon)
  {
    case list_icon:
      oled_draw_H_line((int16_t)(x + 2), (int16_t)(y - 3), 6);
      oled_draw_H_line((int16_t)(x + 2), y, 7);
      oled_draw_H_line((int16_t)(x + 2), (int16_t)(y + 3), 4);
      break;
    case switch_icon:
      oled_draw_circle((int16_t)(x + 5), y, 4);
      oled_draw_V_line((int16_t)(x + 5), (int16_t)(y - 2), 5);
      break;
    case plus_icon:
      oled_draw_circle((int16_t)(x + 5), y, 4);
      oled_draw_V_line((int16_t)(x + 5), (int16_t)(y - 2), 5);
      oled_draw_H_line((int16_t)(x + 3), y, 5);
      break;
    case slider_icon:
      oled_draw_V_line((int16_t)(x + 3), (int16_t)(y - 4), 9);
      oled_draw_V_line((int16_t)(x + 7), (int16_t)(y - 4), 9);
      oled_draw_box((int16_t)(x + 2), (int16_t)(y - 3), 3, 3);
      oled_draw_box((int16_t)(x + 6), (int16_t)(y + 1), 3, 3);
      break;
    case user_icon:
      oled_draw_H_line((int16_t)(x + 2), y, 5);
      oled_draw_pixel((int16_t)(x + 6), (int16_t)(y - 1));
      oled_draw_pixel((int16_t)(x + 6), (int16_t)(y + 1));
      break;
    case flag_icon:
      oled_draw_V_line((int16_t)(x + 3), (int16_t)(y - 4), 9);
      oled_draw_box((int16_t)(x + 4), (int16_t)(y - 4), 5, 4);
      break;
    case power_icon:
      oled_draw_circle((int16_t)(x + 5), (int16_t)(y + 1), 4);
      oled_set_draw_color(0);
      oled_draw_box((int16_t)(x + 3), (int16_t)(y - 4), 5, 3);
      oled_set_draw_color(1);
      oled_draw_V_line((int16_t)(x + 5), (int16_t)(y - 4), 5);
      break;
    case wave_icon:
      /* Crisp oscilloscope pulse waveform (9x7) */
      oled_draw_H_line((int16_t)(x + 1), y, 2);
      oled_draw_line((int16_t)(x + 3), y, (int16_t)(x + 4), (int16_t)(y - 3));
      oled_draw_line((int16_t)(x + 4), (int16_t)(y - 3), (int16_t)(x + 6), (int16_t)(y + 3));
      oled_draw_line((int16_t)(x + 6), (int16_t)(y + 3), (int16_t)(x + 7), y);
      oled_draw_H_line((int16_t)(x + 7), y, 3);
      break;
    case note_icon:
      /* Crisp eighth-note ♪ (8x9) */
      oled_draw_box((int16_t)(x + 2), (int16_t)(y + 1), 3, 3);
      oled_draw_V_line((int16_t)(x + 4), (int16_t)(y - 4), 7);
      oled_draw_H_line((int16_t)(x + 5), (int16_t)(y - 4), 3);
      oled_draw_pixel((int16_t)(x + 7), (int16_t)(y - 3));
      oled_draw_pixel((int16_t)(x + 8), (int16_t)(y - 2));
      break;
    case bulb_icon:
      /* Crisp RGB bulb / LED (9x9) */
      oled_draw_circle((int16_t)(x + 5), (int16_t)(y - 1), 3);
      oled_draw_H_line((int16_t)(x + 4), (int16_t)(y + 3), 3);
      oled_draw_pixel((int16_t)(x + 5), (int16_t)(y + 4));
      oled_draw_pixel((int16_t)(x + 1), (int16_t)(y - 1));
      oled_draw_pixel((int16_t)(x + 9), (int16_t)(y - 1));
      break;
    case chip_icon:
      /* Crisp IC chip with pins (9x9) */
      oled_draw_frame((int16_t)(x + 3), (int16_t)(y - 2), 5, 5);
      oled_draw_pixel((int16_t)(x + 5), y);
      oled_draw_pixel((int16_t)(x + 1), (int16_t)(y - 1));
      oled_draw_pixel((int16_t)(x + 1), (int16_t)(y + 1));
      oled_draw_pixel((int16_t)(x + 9), (int16_t)(y - 1));
      oled_draw_pixel((int16_t)(x + 9), (int16_t)(y + 1));
      oled_draw_pixel((int16_t)(x + 4), (int16_t)(y - 4));
      oled_draw_pixel((int16_t)(x + 6), (int16_t)(y - 4));
      oled_draw_pixel((int16_t)(x + 4), (int16_t)(y + 4));
      oled_draw_pixel((int16_t)(x + 6), (int16_t)(y + 4));
      break;
    case gear_icon:
      /* Crisp settings gear (9x9) */
      oled_draw_circle((int16_t)(x + 5), y, 3);
      oled_draw_pixel((int16_t)(x + 5), y);
      oled_draw_pixel((int16_t)(x + 5), (int16_t)(y - 4));
      oled_draw_pixel((int16_t)(x + 5), (int16_t)(y + 4));
      oled_draw_pixel((int16_t)(x + 1), y);
      oled_draw_pixel((int16_t)(x + 9), y);
      oled_draw_pixel((int16_t)(x + 2), (int16_t)(y - 3));
      oled_draw_pixel((int16_t)(x + 8), (int16_t)(y - 3));
      oled_draw_pixel((int16_t)(x + 2), (int16_t)(y + 3));
      oled_draw_pixel((int16_t)(x + 8), (int16_t)(y + 3));
      break;
    default:
      break;
  }
}

void astra_draw_selector(void)
{
  if (astra_selector.selected_item == NULL) return;

  const int16_t wobble_x = astra_is_editing_slider() ? (int16_t)lroundf(astra_selector.x_wobble.value) : 0;
  const int16_t x = (int16_t)((int16_t)lroundf(astra_camera.x_camera) + LIST_ITEM_LEFT_MARGIN + wobble_x);

  /* Jelly cursor: fast leading edge + follow trailing edge stretch along motion direction */
  float y_a = astra_selector.y_lead.value;
  float y_b = astra_selector.springs_inited ? astra_selector.y_trail.value : y_a;
  if (y_a - y_b > 14.0f) y_b = y_a - 14.0f;
  if (y_b - y_a > 14.0f) y_b = y_a + 14.0f;
  const float y_top_f = (y_a < y_b) ? y_a : y_b;
  const float y_bot_f = ((y_a > y_b) ? y_a : y_b) + astra_selector.h_selector;

  const int16_t y = (int16_t)lroundf(y_top_f + astra_camera.y_camera);
  const int16_t w = (int16_t)lroundf(astra_selector.w_selector);
  const int16_t h = (int16_t)lroundf(y_bot_f - y_top_f);

  astra_tone_t tone = astra_selector.selected_item->tone;
  if (astra_selector.selected_item->type == slider_item
      && astra_to_slider_item(astra_selector.selected_item)->is_confirmed)
  {
    tone = ASTRA_TONE_AMBER;
  }
  const int16_t accent_top = (y < LIST_INFO_BAR_HEIGHT) ? LIST_INFO_BAR_HEIGHT : y;
  const int16_t accent_h = (int16_t)((y + h) - accent_top);
  int16_t accent_w = (int16_t)(w + 10);
  if (astra_selector.selected_item->type == switch_item && x + accent_w > 192)
    accent_w = (int16_t)(192 - x);
  if (accent_h > 0 && accent_w > 0)
    astra_driver_set_accent(x, accent_top, accent_w, accent_h, tone);

  /* Signature Astra Lite XOR highlight pill (1 px chamfered corners) */
  oled_set_draw_color(2);
  oled_draw_box(x, y, w, h);
  if (w > 4 && h > 4)
  {
    oled_draw_pixel(x, y);
    oled_draw_pixel((int16_t)(x + w - 1), y);
    oled_draw_pixel(x, (int16_t)(y + h - 1));
    oled_draw_pixel((int16_t)(x + w - 1), (int16_t)(y + h - 1));
  }

  /* Signature Astra Lite 8px checkerboard dither tail */
  oled_set_draw_color(1);
  for (int16_t i = (int16_t)(x + w); i <= x + w + 7; i += 2)
  {
    if (i >= OLED_WIDTH - 6) break;
    for (int16_t j = y; j < y + h; ++j)
    {
      if (j < LIST_INFO_BAR_HEIGHT || j >= OLED_HEIGHT) continue;
      if ((j & 1) == 0)
        oled_draw_pixel((int16_t)(i + 1), j);
      else
        oled_draw_pixel(i, j);
    }
  }
}

void astra_draw_widget(void)
{
  astra_draw_info_bar();
  astra_draw_pop_up();
  astra_draw_dialog();
}

void astra_draw_list(void)
{
  u8g2_SetClipWindow(&astra_u8g2, 0, LIST_INFO_BAR_HEIGHT, OLED_WIDTH - 6, OLED_HEIGHT);
  astra_draw_list_item();
  astra_draw_selector();
  u8g2_SetMaxClipWindow(&astra_u8g2);
  astra_draw_list_appearance();
}
