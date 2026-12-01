#include "astra_anim.h"
#include "astra_ui_core.h"
#include "astra_ui_draw_driver.h"

#include <math.h>
#include <string.h>

#define ASTRA_TWO_PI 6.2831853f
#define ASTRA_MOTION_DEF(F, Z, R) \
  { 2.0f * (Z) / (ASTRA_TWO_PI * (F)), \
    1.0f / ((ASTRA_TWO_PI * (F)) * (ASTRA_TWO_PI * (F))), \
    (R) * (Z) / (ASTRA_TWO_PI * (F)) }

static const astra_motion_t motions[ASTRA_MOTION_COUNT] = {
  [ASTRA_MOTION_SNAPPY] = ASTRA_MOTION_DEF(4.0f, 0.84f, 1.0f),
  [ASTRA_MOTION_FOLLOW] = ASTRA_MOTION_DEF(2.1f, 0.90f, 0.0f),
  [ASTRA_MOTION_SMOOTH] = ASTRA_MOTION_DEF(2.5f, 1.00f, 0.5f),
  [ASTRA_MOTION_TOGGLE] = ASTRA_MOTION_DEF(3.5f, 0.60f, 1.2f),
  [ASTRA_MOTION_BOUNCY] = ASTRA_MOTION_DEF(3.2f, 0.58f, 1.0f),
  [ASTRA_MOTION_WOBBLE] = ASTRA_MOTION_DEF(8.5f, 0.24f, 0.0f),
};

void astra_spring_init(astra_spring_t *s, astra_motion_id_t motion, float value, float scale)
{
  if (s == NULL) return;
  s->value = value;
  s->target = value;
  s->xp = value;
  s->vel = 0.0f;
  s->motion = (motion < ASTRA_MOTION_COUNT) ? motion : ASTRA_MOTION_SNAPPY;
  const float sc = (scale > 0.001f) ? scale : 1.0f;
  s->eps = 0.35f / sc;
  s->rest = true;
}

void astra_spring_set(astra_spring_t *s, float target)
{
  if (s == NULL) return;
  if (fabsf(target - s->target) > 1e-4f)
  {
    s->target = target;
    s->rest = false;
  }
}

void astra_spring_snap(astra_spring_t *s, float value)
{
  if (s == NULL) return;
  s->value = value;
  s->target = value;
  s->xp = value;
  s->vel = 0.0f;
  s->rest = true;
}

void astra_spring_kick(astra_spring_t *s, float velocity)
{
  if (s == NULL) return;
  s->vel += velocity;
  s->rest = false;
}

bool astra_spring_update(astra_spring_t *s, float dt_sec)
{
  if (s == NULL || dt_sec <= 0.0f) return false;
  if (dt_sec > 0.06f) dt_sec = 0.06f;

  const float x = s->target;
  const float xd = (x - s->xp) / dt_sec;
  s->xp = x;
  if (s->rest && xd == 0.0f) return false;

  const astra_motion_t *m = &motions[s->motion];
  int steps = (int)(dt_sec * 120.0f + 0.999f);
  if (steps < 1) steps = 1;
  const float h = dt_sec / (float)steps;

  /* Explicit stability floor so high dt never diverges */
  const float k2a = h * h * 0.5f + h * m->k1 * 0.5f;
  const float k2b = h * m->k1;
  float k2 = m->k2;
  const float k2min = (k2a > k2b) ? k2a : k2b;
  if (k2 < k2min) k2 = k2min;

  float y = s->value;
  float v = s->vel;
  for (int i = 0; i < steps; ++i)
  {
    y += h * v;
    v += h * (x + m->k3 * xd - y - m->k1 * v) / k2;
  }
  s->value = y;
  s->vel = v;

  if (fabsf(y - x) < s->eps && fabsf(v) < s->eps * 8.0f)
  {
    s->value = x;
    s->vel = 0.0f;
    s->rest = true;
    return false;
  }
  s->rest = false;
  return true;
}

/* ---------- Mechanical Odometer Rolling Text ---------- */

static bool is_pure_ascii(const char *s)
{
  if (s == NULL) return false;
  while (*s != '\0')
  {
    if ((uint8_t)(*s) >= 0x80U) return false;
    ++s;
  }
  return true;
}

void astra_roll_init(astra_roll_t *r, float dur_sec, float stagger_sec)
{
  if (r == NULL) return;
  memset(r, 0, sizeof(*r));
  int d_ms = (int)lroundf(dur_sec * 1000.0f);
  int s_ms = (int)lroundf(stagger_sec * 1000.0f);
  r->dur_ms = (uint16_t)(d_ms >= 30 ? d_ms : 190);
  r->stagger_ms = (uint16_t)(s_ms >= 0 ? s_ms : 28);
  r->inited = true;
}

void astra_roll_reset(astra_roll_t *r, const char *text)
{
  if (r == NULL) return;
  if (!r->inited) astra_roll_init(r, 0.19f, 0.028f);
  if (text == NULL) text = "";
  size_t n = strlen(text);
  if (n > ASTRA_ROLL_MAX) n = ASTRA_ROLL_MAX;
  memcpy(r->text, text, n);
  r->text[n] = '\0';
  r->len = (uint8_t)n;
  for (unsigned i = 0; i < n; ++i)
  {
    r->cell[i].from = r->text[i];
    r->cell[i].to = r->text[i];
    r->cell[i].dir = 0;
    r->cell[i].t_ms = (int16_t)r->dur_ms;
  }
  r->active = false;
}

void astra_roll_set(astra_roll_t *r, const char *text, int8_t dir)
{
  if (r == NULL) return;
  if (!r->inited) astra_roll_init(r, 0.19f, 0.028f);
  if (text == NULL) text = "";
  if (strcmp(r->text, text) == 0) return;

  /* Non-ASCII (e.g. Chinese labels) or initial empty state: snap cleanly */
  if (r->len == 0U || !is_pure_ascii(text) || !is_pure_ascii(r->text))
  {
    astra_roll_reset(r, text);
    return;
  }

  char old_buf[ASTRA_ROLL_MAX + 1];
  const uint8_t old_len = r->len;
  const bool was_active = r->active;
  memcpy(old_buf, r->text, old_len + 1U);

  size_t n = strlen(text);
  if (n > ASTRA_ROLL_MAX) n = ASTRA_ROLL_MAX;
  memcpy(r->text, text, n);
  r->text[n] = '\0';
  r->len = (uint8_t)n;

  const int8_t d = (dir < 0) ? -1 : 1;
  /* Right-aligned comparison so units digit aligns with units digit (e.g. 9% -> 10%, 59s -> 1m00s) */
  unsigned slot = 0U;
  r->active = false;
  for (int i = (int)n - 1; i >= 0; --i)
  {
    const int old_i = (int)old_len - ((int)n - i);
    const char prev_ch = (old_i >= 0 && old_i < (int)old_len) ? old_buf[old_i] : ' ';
    const char next_ch = r->text[i];
    r->cell[i].from = prev_ch;
    r->cell[i].to = next_ch;
    if (prev_ch != next_ch)
    {
      r->cell[i].dir = d;
      /* When rapidly retargeting mid-roll (e.g. fast dial spin), omit stagger for snappy response */
      r->cell[i].t_ms = was_active ? 0 : (int16_t)(-(int)(slot * r->stagger_ms));
      ++slot;
      r->active = true;
    }
    else
    {
      r->cell[i].dir = 0;
      r->cell[i].t_ms = (int16_t)r->dur_ms;
    }
  }
}

bool astra_roll_update(astra_roll_t *r, float dt_sec)
{
  if (r == NULL || !r->active) return false;
  if (dt_sec <= 0.0f) return r->active;
  if (dt_sec > 0.06f) dt_sec = 0.06f;

  int dt_ms = (int)lroundf(dt_sec * 1000.0f);
  if (dt_ms < 1) dt_ms = 1;

  bool still = false;
  for (unsigned i = 0; i < r->len; ++i)
  {
    if (r->cell[i].dir == 0) continue;
    int nt = (int)r->cell[i].t_ms + dt_ms;
    if (nt < (int)r->dur_ms)
    {
      r->cell[i].t_ms = (int16_t)nt;
      still = true;
    }
    else
    {
      r->cell[i].t_ms = (int16_t)r->dur_ms;
      r->cell[i].from = r->cell[i].to;
      r->cell[i].dir = 0;
    }
  }
  r->active = still;
  return still;
}

bool astra_roll_step(astra_roll_t *r, const char *text, int32_t numeric_key)
{
  if (r == NULL) return false;
  if (!r->inited)
  {
    astra_roll_reset(r, text);
    r->last_num = numeric_key;
    return false;
  }
  if (text != NULL && strcmp(r->text, text) != 0)
  {
    const int8_t dir = (numeric_key >= r->last_num) ? 1 : -1;
    astra_roll_set(r, text, dir);
    r->last_num = numeric_key;
  }
  const bool moving = astra_roll_update(r, astra_frame_dt_sec());
  if (moving) astra_mark_animating();
  return moving;
}

static float ease_out_cubic(float t)
{
  if (t <= 0.0f) return 0.0f;
  if (t >= 1.0f) return 1.0f;
  const float inv = 1.0f - t;
  return 1.0f - inv * inv * inv;
}

static void astra_roll_draw_at(const astra_roll_t *r, int16_t start_x, int16_t y_base,
                               int16_t clip_x0, int16_t clip_y0, int16_t clip_x1, int16_t clip_y1)
{
  if (r == NULL || r->len == 0U) return;

  if (!r->active || !is_pure_ascii(r->text))
  {
    oled_draw_UTF8(start_x, y_base, r->text);
    return;
  }

  const int16_t fh = oled_get_str_height();
  const int16_t travel = (int16_t)(fh + 4);
  int16_t slot_top = (int16_t)(y_base - fh - 1);
  int16_t slot_bot = (int16_t)(y_base + 3);
  if (slot_top < clip_y0) slot_top = clip_y0;
  if (slot_bot > clip_y1) slot_bot = clip_y1;
  if (slot_top >= slot_bot) return;

  u8g2_SetClipWindow(&astra_u8g2, (u8g2_uint_t)clip_x0, (u8g2_uint_t)slot_top,
                     (u8g2_uint_t)clip_x1, (u8g2_uint_t)slot_bot);

  int16_t cur_x = start_x;
  for (unsigned i = 0; i < r->len; ++i)
  {
    const int8_t gw = u8g2_GetGlyphWidth(&astra_u8g2, (uint16_t)(uint8_t)r->text[i]);
    const int16_t cw = (gw > 0) ? (int16_t)gw : 0;
    const astra_roll_cell_t *c = &r->cell[i];
    if (c->dir == 0 || c->t_ms <= 0)
    {
      const char ch = (c->dir == 0) ? c->to : c->from;
      if (ch != ' ')
        (void)u8g2_DrawGlyph(&astra_u8g2, (u8g2_uint_t)cur_x, (u8g2_uint_t)y_base, (uint16_t)(uint8_t)ch);
    }
    else
    {
      const float p = ease_out_cubic((float)c->t_ms / (float)r->dur_ms);
      const int16_t shift = (int16_t)lroundf(p * (float)travel);
      /* dir > 0: old slides UP out, new enters from BELOW */
      const int16_t y_old = (int16_t)(y_base - c->dir * shift);
      const int16_t y_new = (int16_t)(y_base + c->dir * (travel - shift));
      if (c->from != ' ')
        (void)u8g2_DrawGlyph(&astra_u8g2, (u8g2_uint_t)cur_x, (u8g2_uint_t)y_old, (uint16_t)(uint8_t)c->from);
      if (c->to != ' ')
        (void)u8g2_DrawGlyph(&astra_u8g2, (u8g2_uint_t)cur_x, (u8g2_uint_t)y_new, (uint16_t)(uint8_t)c->to);
    }
    cur_x = (int16_t)(cur_x + cw);
  }

  /* Restore outer clip window */
  if (clip_x0 == 0 && clip_y0 == 0 && clip_x1 >= OLED_WIDTH && clip_y1 >= OLED_HEIGHT)
    u8g2_SetMaxClipWindow(&astra_u8g2);
  else
    u8g2_SetClipWindow(&astra_u8g2, (u8g2_uint_t)clip_x0, (u8g2_uint_t)clip_y0,
                       (u8g2_uint_t)clip_x1, (u8g2_uint_t)clip_y1);
}

void astra_roll_draw_left(const astra_roll_t *r, int16_t left_x, int16_t y_base,
                          int16_t clip_x0, int16_t clip_y0, int16_t clip_x1, int16_t clip_y1)
{
  astra_roll_draw_at(r, left_x, y_base, clip_x0, clip_y0, clip_x1, clip_y1);
}

void astra_roll_draw_right(const astra_roll_t *r, int16_t right_x, int16_t y_base,
                           int16_t clip_x0, int16_t clip_y0, int16_t clip_x1, int16_t clip_y1)
{
  if (r == NULL || r->len == 0U) return;
  const int16_t total_w = oled_get_UTF8_width(r->text);
  astra_roll_draw_at(r, (int16_t)(right_x - total_w), y_base, clip_x0, clip_y0, clip_x1, clip_y1);
}

/* ---------- Rotating 8-dot Spinner ---------- */

void astra_draw_spinner(int16_t cx, int16_t cy, int16_t radius, uint32_t now_ms)
{
  /* 8 compass directions scaled by 127 */
  static const int8_t dx8[8] = {  0,  90, 127,  90,   0, -90, -127, -90 };
  static const int8_t dy8[8] = { -127, -90,  0,  90, 127,  90,   0, -90 };
  const unsigned head = (unsigned)((now_ms / 85U) & 7U);

  for (unsigned k = 0; k < 5U; ++k)
  {
    const unsigned idx = (head + 8U - k) & 7U;
    const int16_t px = (int16_t)(cx + ((int32_t)dx8[idx] * radius) / 127);
    const int16_t py = (int16_t)(cy + ((int32_t)dy8[idx] * radius) / 127);
    if (k == 0U)
    {
      astra_drv_draw_disc(px, py, 2);
    }
    else if (k <= 2U)
    {
      astra_drv_draw_box((int16_t)(px - 1), (int16_t)(py - 1), 2, 2);
    }
    else
    {
      astra_drv_draw_pixel(px, py);
    }
  }
}
