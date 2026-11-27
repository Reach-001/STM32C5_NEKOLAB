#ifndef ASTRA_ANIM_H
#define ASTRA_ANIM_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Second-order spring dynamics (t3ssel8r / Lumen style), mechanical odometer
 * rolling text, and animated loading spinner for Astra UI Lite (zero malloc).
 */

typedef struct
{
  float k1;
  float k2;
  float k3;
} astra_motion_t;

typedef enum
{
  ASTRA_MOTION_SNAPPY = 0, /* Leading cursor edge, width, dialog button cursor */
  ASTRA_MOTION_FOLLOW,     /* Trailing jelly cursor edge                       */
  ASTRA_MOTION_SMOOTH,     /* Camera scroll, critically damped                 */
  ASTRA_MOTION_TOGGLE,     /* Capsule switch knob: snappy leap + tiny settle   */
  ASTRA_MOTION_BOUNCY,     /* Modal dialog / pop-up entrance                   */
  ASTRA_MOTION_WOBBLE,     /* Slider limit hit horizontal shake                */
  ASTRA_MOTION_COUNT
} astra_motion_id_t;

typedef struct
{
  float value;
  float vel;
  float target;
  float xp;
  float eps;
  astra_motion_id_t motion;
  bool rest;
} astra_spring_t;

void astra_spring_init(astra_spring_t *s, astra_motion_id_t motion, float value, float scale);
void astra_spring_set(astra_spring_t *s, float target);
void astra_spring_snap(astra_spring_t *s, float value);
void astra_spring_kick(astra_spring_t *s, float velocity);
bool astra_spring_update(astra_spring_t *s, float dt_sec);

/* ---------- Mechanical Odometer Rolling Text (ASCII digits/labels) ---------- */

enum
{
  ASTRA_ROLL_MAX = 14,
};

typedef struct
{
  char from;
  char to;
  int8_t dir;
  int16_t t_ms; /* < 0 while waiting for stagger slot */
} astra_roll_cell_t;

typedef struct
{
  char text[ASTRA_ROLL_MAX + 1];
  astra_roll_cell_t cell[ASTRA_ROLL_MAX];
  int32_t last_num;
  uint16_t dur_ms;
  uint16_t stagger_ms;
  uint8_t len;
  bool active;
  bool inited;
} astra_roll_t;

void astra_roll_init(astra_roll_t *r, float dur_sec, float stagger_sec);
void astra_roll_reset(astra_roll_t *r, const char *text);
void astra_roll_set(astra_roll_t *r, const char *text, int8_t dir);
bool astra_roll_update(astra_roll_t *r, float dt_sec);
/* Convenience: auto-init, auto-direction from numeric_key, advance by frame dt & mark animating. */
bool astra_roll_step(astra_roll_t *r, const char *text, int32_t numeric_key);
void astra_roll_draw_left(const astra_roll_t *r, int16_t left_x, int16_t y_base,
                          int16_t clip_x0, int16_t clip_y0, int16_t clip_x1, int16_t clip_y1);
void astra_roll_draw_right(const astra_roll_t *r, int16_t right_x, int16_t y_base,
                           int16_t clip_x0, int16_t clip_y0, int16_t clip_x1, int16_t clip_y1);

/* ---------- Rotating 8-dot Spinner (zero trig LUT) ---------- */
void astra_draw_spinner(int16_t cx, int16_t cy, int16_t radius, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* ASTRA_ANIM_H */
