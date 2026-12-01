#!/usr/bin/env python3
"""Convert a TTF/OTF font into a U8g2 compressed C font array.

Supports ASCII (0x20..0x7E) and arbitrary Unicode codepoints (for future CJK).
Verifies every encoded glyph by round-trip decoding through the exact U8g2
bitstream algorithm before emitting C source.
"""

import argparse
import os
import sys
from PIL import Image, ImageDraw, ImageFont


def bits_needed_unsigned(v: int) -> int:
    if v <= 0:
        return 1
    return v.bit_length()


def bits_needed_signed(v: int) -> int:
    # U8g2 signed decoding: u - (1 << (cnt - 1)), range [-(1<<(cnt-1)), (1<<(cnt-1))-1]
    cnt = 2
    while True:
        half = 1 << (cnt - 1)
        if -half <= v <= half - 1:
            return cnt
        cnt += 1


class BitWriter:
    def __init__(self):
        self.buf = bytearray()
        self.cur = 0
        self.pos = 0

    def write_unsigned(self, val: int, cnt: int):
        assert 0 <= val < (1 << cnt), f"unsigned {val} out of {cnt}-bit range"
        for i in range(cnt):
            if (val >> i) & 1:
                self.cur |= (1 << self.pos)
            self.pos += 1
            if self.pos == 8:
                self.buf.append(self.cur)
                self.cur = 0
                self.pos = 0

    def write_signed(self, val: int, cnt: int):
        half = 1 << (cnt - 1)
        self.write_unsigned(val + half, cnt)

    def finish(self) -> bytes:
        if self.pos > 0:
            self.buf.append(self.cur)
            self.cur = 0
            self.pos = 0
        return bytes(self.buf)


def rle_encode_bitmap(pixels: list[int], bits0: int, bits1: int, writer: BitWriter):
    """Encode 1D row-major bitmap using U8g2 (a=zeros, b=ones, repeat_bit) RLE."""
    max0 = (1 << bits0) - 1
    max1 = (1 << bits1) - 1
    n = len(pixels)
    i = 0
    runs = []
    while i < n:
        z = 0
        while i < n and pixels[i] == 0 and z < max0:
            z += 1
            i += 1
        o = 0
        while i < n and pixels[i] == 1 and o < max1:
            o += 1
            i += 1
        runs.append((z, o))

    idx = 0
    while idx < len(runs):
        a, b = runs[idx]
        rep = 1
        while idx + rep < len(runs) and runs[idx + rep] == (a, b):
            rep += 1
        writer.write_unsigned(a, bits0)
        writer.write_unsigned(b, bits1)
        for _ in range(rep - 1):
            writer.write_unsigned(1, 1)
        writer.write_unsigned(0, 1)
        idx += rep


def verify_glyph_rle(data: bytes, w: int, h: int, expected: list[int],
                     bw: int, bh: int, bx: int, by: int, bd: int,
                     bits0: int, bits1: int,
                     exp_x: int, exp_y: int, exp_d: int):
    """Exact mirror of u8g2_font_decode_glyph() to guarantee 100% accuracy."""
    pos = 0
    bit_pos = 0

    def get_u(cnt: int) -> int:
        nonlocal pos, bit_pos
        val = data[pos] >> bit_pos
        bit_pos_plus = bit_pos + cnt
        if bit_pos_plus >= 8:
            s = 8 - bit_pos
            pos += 1
            if pos < len(data):
                val |= data[pos] << s
            bit_pos_plus -= 8
        val &= (1 << cnt) - 1
        bit_pos = bit_pos_plus
        return val

    def get_s(cnt: int) -> int:
        return get_u(cnt) - (1 << (cnt - 1))

    dw = get_u(bw)
    dh = get_u(bh)
    dx = get_s(bx)
    dy = get_s(by)
    dd = get_s(bd)
    assert (dw, dh, dx, dy, dd) == (w, h, exp_x, exp_y, exp_d), (
        f"header mismatch: {(dw, dh, dx, dy, dd)} != {(w, h, exp_x, exp_y, exp_d)}"
    )
    if dw == 0:
        return

    out = [0] * (dw * dh)
    lx, ly = 0, 0

    def draw_len(cnt: int, fg: int):
        nonlocal lx, ly
        while True:
            rem = dw - lx
            cur = cnt if cnt < rem else rem
            if fg and ly < dh:
                for k in range(cur):
                    out[ly * dw + lx + k] = 1
            if cnt < rem:
                break
            cnt -= rem
            lx = 0
            ly += 1
        lx += cnt

    while True:
        a = get_u(bits0)
        b = get_u(bits1)
        while True:
            draw_len(a, 0)
            draw_len(b, 1)
            if get_u(1) == 0:
                break
        if ly >= dh:
            break

    assert out == expected, f"bitmap mismatch for glyph {dw}x{dh}"


def rasterize_glyph(font: ImageFont.FreeTypeFont, ch: str,
                    threshold: int, mono: bool, bold_px: int = 0):
    """Rasterize a single character and return (w, h, off_x, off_y, advance, pixels).

    off_y follows U8g2 / BDF convention: distance from baseline to BOTTOM of glyph
    bounding box (positive = above baseline, negative = below baseline).
    """
    adv = int(round(font.getlength(ch)))
    # Render onto a generous canvas using anchor="ls" (left, baseline).
    pad = 32
    W, H = 96, 96
    bx0, by0 = pad, pad + 32

    if mono:
        img = Image.new("1", (W, H), 0)
        draw = ImageDraw.Draw(img)
        draw.text((bx0, by0), ch, font=font, fill=1, anchor="ls")
        if bold_px > 0:
            draw.text((bx0 + bold_px, by0), ch, font=font, fill=1, anchor="ls")
        grid = [[1 if img.getpixel((x, y)) else 0 for x in range(W)] for y in range(H)]
    else:
        img = Image.new("L", (W, H), 0)
        draw = ImageDraw.Draw(img)
        draw.text((bx0, by0), ch, font=font, fill=255, anchor="ls")
        if bold_px > 0:
            img2 = Image.new("L", (W, H), 0)
            ImageDraw.Draw(img2).text((bx0 + bold_px, by0), ch, font=font, fill=255, anchor="ls")
            for y in range(H):
                for x in range(W):
                    v = max(img.getpixel((x, y)), img2.getpixel((x, y)))
                    img.putpixel((x, y), v)
        grid = [[1 if img.getpixel((x, y)) >= threshold else 0 for x in range(W)] for y in range(H)]

    # Tight bounding box around lit pixels
    min_x, min_y = W, H
    max_x, max_y = -1, -1
    for y in range(H):
        row = grid[y]
        for x in range(W):
            if row[x]:
                if x < min_x: min_x = x
                if x > max_x: max_x = x
                if y < min_y: min_y = y
                if y > max_y: max_y = y

    if max_x < min_x:
        # Empty glyph (e.g. space)
        return (0, 0, 0, 0, adv, [])

    gw = max_x - min_x + 1
    gh = max_y - min_y + 1
    off_x = min_x - bx0
    # In U8g2: target_y_top = baseline_y - (gh + off_y)
    # Here top is min_y = by0 - (by0 - min_y) => gh + off_y = by0 - min_y => off_y = by0 - min_y - gh = by0 - max_y - 1
    # Check: if a pixel sits right on the baseline (y = by0 - 1, bottom-most row of 'A'),
    # min_y = by0 - gh, max_y = by0 - 1 => off_y = 0, target_y_top = by0 - gh, bottom pixel = by0 - 1. Exact!
    off_y = by0 - max_y - 1
    pixels = [grid[y][x] for y in range(min_y, max_y + 1) for x in range(min_x, max_x + 1)]
    return (gw, gh, off_x, off_y, adv, pixels)


def build_u8g2_font(ttf_path: str, px_size: int, codepoints: list[int],
                    threshold: int = 128, mono: bool = False, bold_px: int = 0) -> bytes:
    font = ImageFont.truetype(ttf_path, px_size)
    glyphs = {}
    for cp in sorted(set(codepoints)):
        glyphs[cp] = rasterize_glyph(font, chr(cp), threshold=threshold, mono=mono, bold_px=bold_px)

    # Determine optimal bit widths
    max_w = max((g[0] for g in glyphs.values()), default=0)
    max_h = max((g[1] for g in glyphs.values()), default=0)
    min_x = min((g[2] for g in glyphs.values()), default=0)
    max_x = max((g[2] for g in glyphs.values()), default=0)
    min_y = min((g[3] for g in glyphs.values()), default=0)
    max_y = max((g[3] for g in glyphs.values()), default=0)
    min_d = min((g[4] for g in glyphs.values()), default=0)
    max_d = max((g[4] for g in glyphs.values()), default=0)

    bw = bits_needed_unsigned(max_w)
    bh = bits_needed_unsigned(max_h)
    bx = max(bits_needed_signed(min_x), bits_needed_signed(max_x))
    by = max(bits_needed_signed(min_y), bits_needed_signed(max_y))
    bd = max(bits_needed_signed(min_d), bits_needed_signed(max_d))

    # Search best (bits0, bits1) for minimum byte size
    best_pair = (4, 3)
    best_total = 1 << 30
    for b0 in range(2, 7):
        for b1 in range(2, 6):
            total = 0
            for cp, (w, h, ox, oy, adv, pix) in glyphs.items():
                wr = BitWriter()
                wr.write_unsigned(w, bw)
                wr.write_unsigned(h, bh)
                wr.write_signed(ox, bx)
                wr.write_signed(oy, by)
                wr.write_signed(adv, bd)
                if w > 0:
                    rle_encode_bitmap(pix, b0, b1, wr)
                total += len(wr.finish()) + (2 if cp <= 255 else 3)
            if total < best_total:
                best_total = total
                best_pair = (b0, b1)

    bits0, bits1 = best_pair

    # Encode ASCII (<=255) section
    ascii_cps = [cp for cp in sorted(glyphs.keys()) if cp <= 255]
    uni_cps = [cp for cp in sorted(glyphs.keys()) if cp > 255]

    ascii_blob = bytearray()
    start_pos_A = 0
    start_pos_a = 0
    found_A = False
    found_a = False

    for cp in ascii_cps:
        if not found_A and cp >= ord('A'):
            start_pos_A = len(ascii_blob)
            found_A = True
        if not found_a and cp >= ord('a'):
            start_pos_a = len(ascii_blob)
            found_a = True

        w, h, ox, oy, adv, pix = glyphs[cp]
        wr = BitWriter()
        wr.write_unsigned(w, bw)
        wr.write_unsigned(h, bh)
        wr.write_signed(ox, bx)
        wr.write_signed(oy, by)
        wr.write_signed(adv, bd)
        if w > 0:
            rle_encode_bitmap(pix, bits0, bits1, wr)
        payload = wr.finish()
        verify_glyph_rle(payload, w, h, pix, bw, bh, bx, by, bd, bits0, bits1, ox, oy, adv)
        entry_len = 2 + len(payload)
        assert entry_len < 256, f"ASCII glyph {cp} too large ({entry_len} bytes)"
        ascii_blob.append(cp)
        ascii_blob.append(entry_len)
        ascii_blob.extend(payload)

    # Terminate ASCII table with 0x00, 0x00
    ascii_blob.extend(b"\x00\x00")
    start_pos_unicode = len(ascii_blob)

    # Unicode lookup table (minimal empty terminator if no unicode glyphs)
    uni_blob = bytearray()
    if not uni_cps:
        # Lookup table: 1 entry (offset=4, end=0xFFFF) + 0x0000 terminator
        uni_blob.extend(b"\x00\x04\xff\xff\x00\x00")
    else:
        # Build single-chunk unicode lookup table
        glyph_stream = bytearray()
        for cp in uni_cps:
            w, h, ox, oy, adv, pix = glyphs[cp]
            wr = BitWriter()
            wr.write_unsigned(w, bw)
            wr.write_unsigned(h, bh)
            wr.write_signed(ox, bx)
            wr.write_signed(oy, by)
            wr.write_signed(adv, bd)
            if w > 0:
                rle_encode_bitmap(pix, bits0, bits1, wr)
            payload = wr.finish()
            verify_glyph_rle(payload, w, h, pix, bw, bh, bx, by, bd, bits0, bits1, ox, oy, adv)
            entry_len = 3 + len(payload)
            assert entry_len < 256
            glyph_stream.append((cp >> 8) & 0xFF)
            glyph_stream.append(cp & 0xFF)
            glyph_stream.append(entry_len)
            glyph_stream.extend(payload)
        glyph_stream.extend(b"\x00\x00")
        uni_blob.extend(b"\x00\x04\xff\xff")
        uni_blob.extend(glyph_stream)

    # Reference metrics for header
    def metric_ascent(ch_code, fallback):
        if ch_code in glyphs and glyphs[ch_code][1] > 0:
            _, gh, _, oy, _, _ = glyphs[ch_code]
            return gh + oy
        return fallback

    def metric_descent(ch_code, fallback):
        if ch_code in glyphs and glyphs[ch_code][1] > 0:
            return glyphs[ch_code][3]
        return fallback

    ascent_A = metric_ascent(ord('A'), max_h)
    descent_g = metric_descent(ord('g'), min_y)
    ascent_p = metric_ascent(ord('('), ascent_A)
    descent_p = metric_descent(ord(')'), descent_g)

    header = bytearray(23)
    header[0] = len(glyphs) & 0xFF
    header[1] = 0  # bbx_mode = 0 (proportional / tight BBX, transparent mode)
    header[2] = bits0
    header[3] = bits1
    header[4] = bw
    header[5] = bh
    header[6] = bx
    header[7] = by
    header[8] = bd
    header[9] = max_w & 0xFF
    header[10] = max_h & 0xFF
    header[11] = min_x & 0xFF
    header[12] = min_y & 0xFF
    header[13] = ascent_A & 0xFF
    header[14] = descent_g & 0xFF
    header[15] = ascent_p & 0xFF
    header[16] = descent_p & 0xFF
    header[17] = (start_pos_A >> 8) & 0xFF
    header[18] = start_pos_A & 0xFF
    header[19] = (start_pos_a >> 8) & 0xFF
    header[20] = start_pos_a & 0xFF
    header[21] = (start_pos_unicode >> 8) & 0xFF
    header[22] = start_pos_unicode & 0xFF

    return bytes(header + ascii_blob + uni_blob)


def format_c_array(name: str, data: bytes, comment: str = "") -> str:
    lines = []
    if comment:
        lines.append(f"/* {comment} */")
    lines.append(f'const uint8_t {name}[{len(data)}] U8G2_FONT_SECTION("{name}") = {{')
    for i in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in data[i:i + 16])
        comma = "," if i + 16 < len(data) else ""
        lines.append(f"  {chunk}{comma}")
    lines.append("};")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description="Convert TTF/OTF font to U8g2 C array.")
    ap.add_argument("ttf", help="Path to .ttf / .otf file")
    ap.add_argument("--size", type=int, required=True, help="Pixel size")
    ap.add_argument("--name", required=True, help="C array symbol name")
    ap.add_argument("--threshold", type=int, default=128, help="Alpha cutoff (0-255)")
    ap.add_argument("--mono", action="store_true", help="Use FreeType 1-bit mono hinting")
    ap.add_argument("--bold", type=int, default=0, help="Faux-bold horizontal pixel smear")
    args = ap.parse_args()

    cps = list(range(32, 127))
    blob = build_u8g2_font(args.ttf, args.size, cps,
                           threshold=args.threshold, mono=args.mono, bold_px=args.bold)
    print(format_c_array(args.name, blob,
                         f"{os.path.basename(args.ttf)} {args.size}px ({len(cps)} glyphs, {len(blob)} bytes)"))


if __name__ == "__main__":
    main()
