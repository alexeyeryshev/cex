#!/usr/bin/env python3
"""Writes PNG files again with a better compression. The pixels and the color space stay the same, and other metadata goes away.

ImageIO and `sips` compress fast, so their files are up to a third larger. For each row, this program tries the five filters of PNG
and takes the one with the smallest bytes. It accepts only RGBA with 8 bits, as in the app icon.
Usage: small_png.py FILE.png ...
"""
import struct, sys, zlib

def parts(data):
    at = 8
    while at < len(data):
        size, kind = struct.unpack_from(">I4s", data, at)
        yield kind, data[at + 8:at + 8 + size]
        at += 12 + size

def guess(kind, left, above, corner):
    """What a filter expects for a byte. PNG stores only the difference from this."""
    if kind == 4:
        to = left + above - corner
        return min((abs(to - left), 0, left), (abs(to - above), 1, above), (abs(to - corner), 2, corner))[2]
    return (0, left, above, (left + above) // 2)[kind]

def shrink(data):
    found = list(parts(data))
    width, height, bits, color, _, _, interlace = struct.unpack(">IIBBBBB", found[0][1])
    if (bits, color, interlace) != (8, 6, 0): raise SystemExit("not an RGBA picture with 8 bits")
    raw, size = zlib.decompress(b"".join(body for kind, body in found if kind == b"IDAT")), 4 * width
    above, out = bytes(size + 4), bytearray()  # Each row has one empty pixel on its left side.
    for y in range(height):
        at = y * (size + 1)
        row = bytearray(size + 4)
        for i, x in enumerate(raw[at + 1:at + 1 + size], 4): row[i] = (x + guess(raw[at], row[i - 4], above[i], above[i - 4])) & 255
        rows = [bytes([kind]) + bytes((row[i] - guess(kind, row[i - 4], above[i], above[i - 4])) & 255 for i in range(4, size + 4)) for kind in range(5)]
        out += min(rows, key=lambda r: sum(min(x, 256 - x) for x in r[1:]))
        above = row
    packs = [zlib.compressobj(9, zlib.DEFLATED, 15, memory, how) for memory in (8, 9) for how in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FILTERED)]
    small = min((p.compress(out) + p.flush() for p in packs), key=len)
    kept = [p for p in found if p[0] in (b"IHDR", b"sRGB", b"gAMA", b"cHRM", b"iCCP")] + [(b"IDAT", small), (b"IEND", b"")]
    return data[:8] + b"".join(struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body)) for kind, body in kept)

for path in sys.argv[1:]:
    old = open(path, "rb").read()
    new = shrink(old)
    if len(new) < len(old): open(path, "wb").write(new)
    print(f"{path}: {len(old)} → {min(len(new), len(old))} bytes")
