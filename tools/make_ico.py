#!/usr/bin/env python3
"""Builds resources/logo.ico (the exe's icon) from resources/logo.png.

    python tools/make_ico.py [input.png [output.ico]]

Needs only the Python standard library. The ICO holds PNG-compressed images at 16, 24, 32, 48, 64, 128 and 256 pixels,
which is what Explorer, the taskbar and the Start menu pick from. The source is expected to be pixel art (it is 32x32
today), so every size is made from it by whole-number steps: the source is enlarged by an exact integer factor with
nearest-neighbor, and then, when the target is smaller than that, reduced by an exact integer factor by averaging. That
keeps pixel edges crisp at 64, 128 and 256 and avoids the uneven pixel widths a straight resize to 48 would give.

The exe picks the icon up through src/platform/VolcanoClient.rc, which ninja rebuilds when the ICO changes.
"""
import math
import struct
import sys
import zlib

SIZES = (16, 24, 32, 48, 64, 128, 256)
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"


def read_png(path):
    """Returns (width, height, rgba bytes). Supports 8-bit RGB and RGBA images that aren't interlaced."""
    data = open(path, "rb").read()
    if data[:8] != PNG_SIGNATURE:
        raise ValueError(f"{path} is not a PNG file")

    position = 8
    header = None
    compressed = bytearray()
    while position < len(data):
        length, kind = struct.unpack_from(">I4s", data, position)
        body = data[position + 8:position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            compressed += body
        elif kind == b"IEND":
            break
    if header is None:
        raise ValueError(f"{path} has no IHDR chunk")

    width, height, depth, color_type, _, _, interlace = header
    if depth != 8 or color_type not in (2, 6) or interlace != 0:
        raise ValueError(f"{path}: only 8-bit RGB or RGBA images without interlacing are supported "
                         f"(got depth {depth}, color type {color_type}, interlace {interlace})")

    channels = 4 if color_type == 6 else 3
    stride = width * channels
    raw = zlib.decompress(bytes(compressed))
    rows = []
    previous = bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        filter_type = raw[start]
        line = bytearray(raw[start + 1:start + 1 + stride])
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = previous[i]
            up_left = previous[i - channels] if i >= channels else 0
            if filter_type == 1:
                line[i] = (line[i] + left) & 255
            elif filter_type == 2:
                line[i] = (line[i] + up) & 255
            elif filter_type == 3:
                line[i] = (line[i] + (left + up) // 2) & 255
            elif filter_type == 4:
                p = left + up - up_left
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - up_left)
                predictor = left if pa <= pb and pa <= pc else (up if pb <= pc else up_left)
                line[i] = (line[i] + predictor) & 255
            elif filter_type != 0:
                raise ValueError(f"{path}: unknown PNG filter {filter_type}")
        rows.append(line)
        previous = line

    pixels = bytearray()
    for line in rows:
        if channels == 4:
            pixels += line
        else:
            for x in range(width):
                pixels += line[x * 3:x * 3 + 3] + b"\xff"
    return width, height, bytes(pixels)


def write_png(width, height, rgba):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    rows = b"".join(b"\x00" + rgba[y * width * 4:(y + 1) * width * 4] for y in range(height))
    return (PNG_SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def resize(width, height, rgba, size):
    """Makes a size x size image from a square one by an exact enlarge, then an exact reduce. See the module text."""
    if width != height:
        raise ValueError(f"The icon source must be square (it is {width}x{height}).")
    divisor = math.gcd(width, size)
    enlarge = size // divisor      # Nearest-neighbor factor.
    reduce_by = width // divisor   # Averaging factor afterwards (1 when the target is a multiple of the source).
    big = width * enlarge          # big = size * reduce_by

    out = bytearray(size * size * 4)
    for y in range(size):
        for x in range(size):
            total_alpha = 0
            red = green = blue = 0
            for dy in range(reduce_by):
                source_y = (y * reduce_by + dy) // enlarge
                for dx in range(reduce_by):
                    source_x = (x * reduce_by + dx) // enlarge
                    i = (source_y * width + source_x) * 4
                    alpha = rgba[i + 3]
                    total_alpha += alpha
                    red += rgba[i] * alpha          # Weighted by alpha, so clear pixels don't darken the edges.
                    green += rgba[i + 1] * alpha
                    blue += rgba[i + 2] * alpha
            o = (y * size + x) * 4
            samples = reduce_by * reduce_by
            if total_alpha:
                out[o] = round(red / total_alpha)
                out[o + 1] = round(green / total_alpha)
                out[o + 2] = round(blue / total_alpha)
            out[o + 3] = round(total_alpha / samples)
    return bytes(out)


def build_ico(images):
    """images: list of (size, png bytes). Returns the .ico file."""
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = len(header) + 16 * len(images)
    entries = b""
    blobs = b""
    for size, png in images:
        entries += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(png), offset + len(blobs))
        blobs += png
    return header + entries + blobs


def main():
    source = sys.argv[1] if len(sys.argv) > 1 else "resources/logo.png"
    target = sys.argv[2] if len(sys.argv) > 2 else "resources/logo.ico"
    width, height, rgba = read_png(source)
    print(f"{source}: {width}x{height}")

    images = []
    for size in SIZES:
        png = write_png(size, size, resize(width, height, rgba, size))
        images.append((size, png))
        print(f"  {size:3}x{size:<3} {len(png):6} bytes")
    open(target, "wb").write(build_ico(images))
    print(f"Wrote {target}")


if __name__ == "__main__":
    main()
