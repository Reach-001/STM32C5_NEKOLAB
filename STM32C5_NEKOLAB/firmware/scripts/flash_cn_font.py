#!/usr/bin/env python3
"""Rasterize a CJK TTF font (e.g. MapleMonoNormal-NF-CN-Medium.ttf) into the
CNF1 1-bit external Flash font image (default 20x20, 19px) and optionally
upload it over USART2.
"""

import argparse
import os
import struct
import time
import zlib
from PIL import Image, ImageDraw, ImageFont

CNF1_MAGIC = 0x434E4631  # "CNF1"
CNF1_VERSION = 1
CP_START = 0x4E00
CP_COUNT = 0x5200  # U+4E00 .. U+9FFF (20,992 codepoints)
DATA_OFFSET = 0x1000  # Sector-aligned start of bitmap table


def rasterize_cjk(font: ImageFont.FreeTypeFont, ch: str, box: int, threshold: int) -> bytes:
    """Render one CJK character cleanly centered into a box x box MSB-first 1-bit tile."""
    stride = (box + 7) // 8
    glyph_bytes = stride * box

    img = Image.new("L", (box + 12, box + 12), 0)
    draw = ImageDraw.Draw(img)
    bbox = draw.textbbox((0, 0), ch, font=font)
    bw = bbox[2] - bbox[0]
    bh = bbox[3] - bbox[1]
    if bw <= 0 or bh <= 0:
        return bytes(glyph_bytes)

    ox = (box - bw) // 2 - bbox[0]
    oy = (box - bh) // 2 - bbox[1]
    # Keep optical vertical center for thin horizontal characters like "一"
    if bh <= max(5, box // 3):
        oy = (box // 2) - (bbox[1] + bbox[3]) // 2

    tile = Image.new("L", (box, box), 0)
    ImageDraw.Draw(tile).text((ox, oy), ch, font=font, fill=255)

    out = bytearray(glyph_bytes)
    pix = tile.load()
    for y in range(box):
        base = y * stride
        for x in range(box):
            if pix[x, y] >= threshold:
                out[base + (x >> 3)] |= (0x80 >> (x & 7))
    return bytes(out)


def build_font_image(ttf_path: str, box: int = 20, px_size: int = 19,
                     ascent: int = 16, threshold: int = 110) -> bytes:
    font = ImageFont.truetype(ttf_path, px_size)
    stride = (box + 7) // 8
    glyph_bytes = stride * box

    hdr_body = struct.pack(
        "<IHHHHHHIII",
        CNF1_MAGIC, CNF1_VERSION,
        box, box, box, ascent, 0,
        CP_START, CP_COUNT, DATA_OFFSET,
    )
    hdr_crc = zlib.crc32(hdr_body) & 0xFFFFFFFF
    header = hdr_body + struct.pack("<I", hdr_crc)
    assert len(header) == 32

    img = bytearray(DATA_OFFSET + CP_COUNT * glyph_bytes)
    img[0:32] = header
    for i in range(32, DATA_OFFSET):
        img[i] = 0xFF

    t0 = time.time()
    for i in range(CP_COUNT):
        cp = CP_START + i
        glyph = rasterize_cjk(font, chr(cp), box=box, threshold=threshold)
        off = DATA_OFFSET + i * glyph_bytes
        img[off:off + glyph_bytes] = glyph
        if (i + 1) % 4000 == 0 or i + 1 == CP_COUNT:
            print(f"  rasterized {i + 1}/{CP_COUNT} glyphs ({time.time() - t0:.1f}s)...", flush=True)

    return bytes(img)


def save_preview(img_bytes: bytes, out_png: str):
    magic, ver, gw, gh, adv, asc, _res, cp0, cnt, off, _crc = struct.unpack("<IHHHHHHIIII", img_bytes[:32])
    assert magic == CNF1_MAGIC and ver == CNF1_VERSION
    stride = (gw + 7) // 8
    gbytes = stride * gh

    lines = [
        "外设控制  蜂鸣器  开机音效  掉电保存",
        "串口调试  波特率  屏幕测试  系统信息",
        "待机仪表盘  亮度  占空比  中文界面",
        "普冉闪存  读取校验通过  一二三四五",
    ]
    W = max(280, 16 + max(len(l) for l in lines) * gw)
    H = len(lines) * (gh + 8) + 12
    canvas = Image.new("RGB", (W, H), (12, 16, 26))
    for li, text in enumerate(lines):
        x = 8
        y0 = 6 + li * (gh + 8)
        for ch in text:
            cp = ord(ch)
            if cp == 32:
                x += gw // 2
                continue
            if cp0 <= cp < cp0 + cnt:
                goff = off + (cp - cp0) * gbytes
                g = img_bytes[goff:goff + gbytes]
                for py in range(gh):
                    rbase = py * stride
                    for px in range(gw):
                        if g[rbase + (px >> 3)] & (0x80 >> (px & 7)):
                            if x + px < W and y0 + py < H:
                                canvas.putpixel((x + px, y0 + py), (235, 246, 255))
                x += adv
    canvas.resize((W * 2, H * 2), Image.NEAREST).save(out_png)
    print(f"Saved preview PNG: {out_png} ({gw}x{gh})")


def upload_serial(port: str, baud: int, img_bytes: bytes):
    import serial

    total_pages = (len(img_bytes) + 255) // 256
    t0 = time.time()
    with serial.Serial(port, baud, timeout=2.0) as ser:
        time.sleep(0.2)
        _ = ser.read(ser.in_waiting)
        ser.write(b"\r\nflash upload\r\n")
        ser.flush()

        deadline = time.time() + 3.0
        buf = b""
        while time.time() < deadline:
            chunk = ser.read(ser.in_waiting or 1)
            if chunk:
                buf += chunk
                if b"READY" in buf:
                    break
        if b"READY" not in buf:
            raise RuntimeError(f"MCU did not enter upload mode (got: {buf!r})")
        print("MCU ready, uploading pages...", flush=True)

        written = 0
        skipped = 0
        for p in range(total_pages):
            addr = p * 256
            payload = img_bytes[addr:addr + 256]
            if (addr & 0xFFF) != 0 and all(b == 0xFF for b in payload):
                skipped += 1
                continue

            body = struct.pack("<IH", addr, len(payload)) + payload
            crc = zlib.crc32(body) & 0xFFFFFFFF
            frame = b"\xAA\x55" + struct.pack("<IHI", addr, len(payload), crc) + payload

            ok = False
            for _attempt in range(4):
                ser.write(frame)
                ser.flush()
                ack = ser.read(1)
                if ack == b"K":
                    ok = True
                    break
                time.sleep(0.05)
                _ = ser.read(ser.in_waiting)
            if not ok:
                raise RuntimeError(f"Failed at page 0x{addr:06X}")
            written += 1
            if (p + 1) % 512 == 0 or p + 1 == total_pages:
                pct = (p + 1) * 100.0 / total_pages
                elapsed = time.time() - t0
                print(f"  {pct:5.1f}% ({written} pages written, {skipped} blank skipped, {elapsed:.1f}s)", flush=True)

        end_body = struct.pack("<IH", 0, 0)
        end_crc = zlib.crc32(end_body) & 0xFFFFFFFF
        ser.write(b"\xAA\x55" + struct.pack("<IHI", 0, 0, end_crc))
        ser.flush()
        done = ser.read(1)
        if done != b"D":
            raise RuntimeError(f"Expected finish ACK 'D', got {done!r}")
        print(f"Upload complete in {time.time() - t0:.1f}s!", flush=True)


def main():
    ap = argparse.ArgumentParser(description="Build and upload CNF1 CJK font to PY25Q128HA.")
    ap.add_argument("--ttf", default=os.path.expanduser("~/Library/Fonts/MapleMonoNormal-NF-CN-Medium.ttf"))
    ap.add_argument("--box", type=int, default=20, help="Glyph cell size (16..20, default 20)")
    ap.add_argument("--size", type=int, default=19, help="FreeType pixel size (default 19)")
    ap.add_argument("--ascent", type=int, default=16, help="Baseline ascent in px (default 16)")
    ap.add_argument("--threshold", type=int, default=110, help="1-bit binarization threshold (default 110)")
    ap.add_argument("--out", help="Save binary CNF1 image to file")
    ap.add_argument("--bin", help="Use pre-built binary CNF1 image instead of rasterizing")
    ap.add_argument("--preview", help="Save rendered sample preview PNG")
    ap.add_argument("--port", help="Upload to STM32C542 over serial port (e.g. /dev/cu.usbmodemb7024c583)")
    ap.add_argument("--baud", type=int, default=115200)
    args = ap.parse_args()

    if args.bin:
        with open(args.bin, "rb") as f:
            img = f.read()
        print(f"Loaded {len(img)} bytes from {args.bin}")
    else:
        print(f"Rasterizing {args.ttf} ({args.box}x{args.box}, {args.size}px, threshold={args.threshold})...")
        img = build_font_image(args.ttf, box=args.box, px_size=args.size,
                               ascent=args.ascent, threshold=args.threshold)
        print(f"Built CNF1 image: {len(img)} bytes ({len(img) / 1024:.1f} KiB)")

    if args.out:
        with open(args.out, "wb") as f:
            f.write(img)
        print(f"Saved binary image: {args.out}")

    if args.preview:
        save_preview(img, args.preview)

    if args.port:
        upload_serial(args.port, args.baud, img)


if __name__ == "__main__":
    main()
