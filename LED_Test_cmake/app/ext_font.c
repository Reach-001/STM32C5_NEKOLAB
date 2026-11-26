#include "ext_font.h"
#include "ext_flash.h"

#include <stddef.h>
#include <string.h>

/*
 * External SPI2 Flash CJK bitmap font engine with 64-slot LRU cache.
 *
 * Flash layout at 0x00000000:
 *   [0x000000 .. 0x00001F] 32-byte ext_font_header_t (magic "CNF1" + header CRC32)
 *   [data_offset ..]       cp_count * glyph_bytes raw 1-bit MSB-first bitmaps
 *
 * Supports 12x12 up to 20x20 glyphs (e.g. 16x16 = 32 B/glyph or 20x20 = 60 B/glyph).
 * Direct O(1) lookup: addr = data_offset + (cp - cp_start) * glyph_bytes.
 * At SPI2 18 MHz, a 20x20 cache miss takes ~29 us; during UI rendering/scrolling
 * the 64-slot RAM cache achieves >98% hit rate (<1 us/glyph).
 */
enum
{
  EXT_FONT_MAGIC      = 0x434E4631UL, /* "CNF1" */
  EXT_FONT_VERSION    = 1U,
  EXT_FONT_CACHE_SIZE = 64U,
};

typedef struct __attribute__((packed))
{
  uint32_t magic;
  uint16_t version;
  uint16_t glyph_w;
  uint16_t glyph_h;
  uint16_t advance_x;
  uint16_t ascent;
  uint16_t reserved;
  uint32_t cp_start;
  uint32_t cp_count;
  uint32_t data_offset;
  uint32_t header_crc32;
} ext_font_header_t;

_Static_assert(sizeof(ext_font_header_t) == 32U, "ext_font_header_t must be 32 bytes");

typedef struct
{
  uint32_t cp;
  uint32_t stamp;
  uint8_t bitmap[EXT_FONT_MAX_BYTES];
} cache_slot_t;

static bool font_valid;
static uint8_t glyph_w = 20U;
static uint8_t glyph_h = 20U;
static uint8_t glyph_ascent = 16U;
static uint8_t glyph_stride = 3U;
static uint8_t glyph_bytes = 60U;
static uint32_t cp_start;
static uint32_t cp_count;
static uint32_t data_offset;
static cache_slot_t cache[EXT_FONT_CACHE_SIZE];
static uint32_t lru_clock;

static uint32_t calc_crc32(const void *data, size_t len)
{
  const uint8_t *p = (const uint8_t *)data;
  uint32_t crc = 0xFFFFFFFFUL;
  for (size_t i = 0; i < len; ++i)
  {
    crc ^= p[i];
    for (unsigned b = 0; b < 8U; ++b)
      crc = (crc >> 1U) ^ (0xEDB88320UL & (uint32_t)-(int32_t)(crc & 1U));
  }
  return ~crc;
}

bool ext_font_init(void)
{
  font_valid = false;
  memset(cache, 0, sizeof(cache));
  lru_clock = 0U;

  const ext_flash_info_t *fl = ext_flash_info();
  if (!fl->detected) return false;

  ext_font_header_t hdr;
  if (!ext_flash_read(0U, (uint8_t *)&hdr, sizeof(hdr))) return false;
  if (hdr.magic != EXT_FONT_MAGIC || hdr.version != EXT_FONT_VERSION) return false;
  if (hdr.glyph_w < 12U || hdr.glyph_w > EXT_FONT_MAX_W) return false;
  if (hdr.glyph_h < 12U || hdr.glyph_h > EXT_FONT_MAX_H) return false;
  if (hdr.cp_count == 0U || hdr.cp_count > 0x6000U) return false;

  const uint32_t stride = (hdr.glyph_w + 7U) / 8U;
  const uint32_t bpg = stride * hdr.glyph_h;
  if (stride == 0U || stride > EXT_FONT_MAX_STRIDE || bpg > EXT_FONT_MAX_BYTES) return false;
  if (hdr.data_offset + hdr.cp_count * bpg > fl->capacity_bytes) return false;

  const uint32_t crc = calc_crc32(&hdr, sizeof(hdr) - sizeof(uint32_t));
  if (crc != hdr.header_crc32) return false;

  glyph_w = (uint8_t)hdr.glyph_w;
  glyph_h = (uint8_t)hdr.glyph_h;
  glyph_ascent = (uint8_t)((hdr.ascent > 0U && hdr.ascent <= hdr.glyph_h) ? hdr.ascent : (hdr.glyph_h - 3U));
  glyph_stride = (uint8_t)stride;
  glyph_bytes = (uint8_t)bpg;
  cp_start = hdr.cp_start;
  cp_count = hdr.cp_count;
  data_offset = hdr.data_offset;
  font_valid = true;
  return true;
}

bool ext_font_ready(void)
{
  return font_valid;
}

uint32_t ext_font_glyph_count(void)
{
  return font_valid ? cp_count : 0U;
}

uint8_t ext_font_width(void)
{
  return glyph_w;
}

uint8_t ext_font_height(void)
{
  return glyph_h;
}

uint8_t ext_font_ascent(void)
{
  return glyph_ascent;
}

uint8_t ext_font_stride(void)
{
  return glyph_stride;
}

const uint8_t *ext_font_get_glyph(uint32_t codepoint)
{
  if (!font_valid || codepoint < cp_start || codepoint >= cp_start + cp_count)
    return NULL;

  unsigned victim = 0U;
  uint32_t oldest = 0xFFFFFFFFUL;
  for (unsigned i = 0; i < EXT_FONT_CACHE_SIZE; ++i)
  {
    if (cache[i].cp == codepoint)
    {
      cache[i].stamp = ++lru_clock;
      return cache[i].bitmap;
    }
    if (cache[i].cp == 0U)
    {
      victim = i;
      oldest = 0U;
    }
    else if (cache[i].stamp < oldest)
    {
      oldest = cache[i].stamp;
      victim = i;
    }
  }

  const uint32_t addr = data_offset + (codepoint - cp_start) * (uint32_t)glyph_bytes;
  if (!ext_flash_read(addr, cache[victim].bitmap, glyph_bytes))
    return NULL;

  cache[victim].cp = codepoint;
  cache[victim].stamp = ++lru_clock;
  return cache[victim].bitmap;
}
