#ifndef APP_EXT_FONT_H
#define APP_EXT_FONT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum
{
  EXT_FONT_MAX_W      = 20U,
  EXT_FONT_MAX_H      = 20U,
  EXT_FONT_MAX_STRIDE = 3U,  /* ceil(20 / 8) bytes per row */
  EXT_FONT_MAX_BYTES  = 60U, /* up to 20x20 1-bit row-major MSB-first */
};

bool ext_font_init(void);
bool ext_font_ready(void);
uint32_t ext_font_glyph_count(void);
uint8_t ext_font_width(void);
uint8_t ext_font_height(void);
uint8_t ext_font_ascent(void);
uint8_t ext_font_stride(void);
const uint8_t *ext_font_get_glyph(uint32_t codepoint);

#ifdef __cplusplus
}
#endif

#endif /* APP_EXT_FONT_H */
