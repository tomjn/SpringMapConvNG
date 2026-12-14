#!/usr/bin/env bash
# Integration test for mapdecompile -mips.
# Compiles a 128x128 map (1024x1024 texture) with its own -mip1, -mip2 and -mip3
# textures, decompiles it and checks:
#   - mip1.png, mip2.png and mip3.png are 512, 256 and 128 px and match the
#     images that were compiled in, within the loss of DXT1
#   - without -mips no mip images are written and the other files are unchanged
# Every 4x4 block of every image has its own two colours, one on its top row and
# left column, so a tile in the wrong place or flipped does not match.
#
# Usage: tests/decompile_miptextures.sh [mapcompile] [mapdecompile]
#        (default: build/mapcompile and build/mapdecompile)
set -euo pipefail

abspath() {
	if [ ! -x "$1" ]; then
		echo "not found/executable: $1" >&2
		exit 2
	fi
	echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
}
MAPCOMPILE="$(abspath "${1:-build/mapcompile}")"
MAPDECOMPILE="$(abspath "${2:-build/mapdecompile}")"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

cat >"$WORK/images.py" <<'PY'
import struct, zlib

def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)

# The colour of pixel (x, y) in the image for a mip level.
def pixel(level, x, y):
    bx, by = x // 4, y // 4
    r, g, b = (bx * 37 + level * 61) % 200, (by * 53 + level * 89) % 200, (level * 70 + 20) % 200
    if x % 4 == 0 or y % 4 == 0:
        return (r + 48, g + 48, b + 48)
    return (r, g, b)

def write(path, level):
    size = 1024 >> level
    rows = b"".join(b"\x00" + b"".join(bytes(pixel(level, x, y)) for x in range(size)) for y in range(size))
    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(rows, 9))
    data += chunk(b"IEND", b"")
    open(path, "wb").write(data)

# Read an 8-bit RGB or RGBA PNG as (width, height, channels, bytes).
def read(path):
    data = open(path, "rb").read()
    pos, idat = 8, b""
    while pos < len(data):
        length, tag = struct.unpack_from(">I4s", data, pos)
        body = data[pos + 8:pos + 8 + length]
        if tag == b"IHDR":
            w, h, depth, colour = struct.unpack_from(">IIBB", body)
            assert depth == 8 and colour in (2, 6), f"FAIL: {path} is not 8-bit RGB(A)"
            n = 3 if colour == 2 else 4
        elif tag == b"IDAT":
            idat += body
        pos += 12 + length
    raw = zlib.decompress(idat)
    stride = w * n
    out = bytearray()
    prev = bytes(stride)
    for y in range(h):
        kind = raw[y * (stride + 1)]
        row = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = row[i - n] if i >= n else 0
            b = prev[i]
            c = prev[i - n] if i >= n else 0
            if kind == 1:
                row[i] = (row[i] + a) & 0xff
            elif kind == 2:
                row[i] = (row[i] + b) & 0xff
            elif kind == 3:
                row[i] = (row[i] + (a + b) // 2) & 0xff
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                row[i] = (row[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 0xff
        out += row
        prev = bytes(row)
    return w, h, n, bytes(out)
PY

PYTHONPATH="$WORK" python3 - "$WORK" <<'PY'
import sys, images
work = sys.argv[1]
images.write(f"{work}/tex.png", 0)
for level in (1, 2, 3):
    images.write(f"{work}/in{level}.png", level)
PY

"$MAPCOMPILE" -t "$WORK/tex.png" -mip1 "$WORK/in1.png" -mip2 "$WORK/in2.png" -mip3 "$WORK/in3.png" -ct 4 -th 0 -o "$WORK/map" >/dev/null

mkdir "$WORK/with" "$WORK/without"
cp "$WORK/map.smf" "$WORK/map.smt" "$WORK/with/"
cp "$WORK/map.smf" "$WORK/map.smt" "$WORK/without/"
"$MAPDECOMPILE" -directory "$WORK/with" -mapfile map.smf -mips >/dev/null
"$MAPDECOMPILE" -directory "$WORK/without" -mapfile map.smf >/dev/null

PYTHONPATH="$WORK" python3 - "$WORK" <<'PY'
import filecmp, os, sys, images
work = sys.argv[1]

for level, name in enumerate(["texture.png", "mip1.png", "mip2.png", "mip3.png"]):
    w, h, n, data = images.read(f"{work}/with/{name}")
    size = 1024 >> level
    assert (w, h) == (size, size), f"FAIL: {name} is {w}x{h}, expected {size}x{size}"
    for y in range(h):
        for x in range(w):
            got = data[(y * w + x) * n:(y * w + x) * n + 3]
            want = images.pixel(level, x, y)
            assert all(abs(a - b) <= 12 for a, b in zip(got, want)), f"FAIL: {name} ({x},{y}) is {tuple(got)}, compiled {want}"

extra = sorted(set(os.listdir(f"{work}/with")) - set(os.listdir(f"{work}/without")))
assert extra == ["mip1.png", "mip2.png", "mip3.png"], f"FAIL: -mips added {extra}"
for name in os.listdir(f"{work}/without"):
    assert filecmp.cmp(f"{work}/with/{name}", f"{work}/without/{name}", shallow=False), f"FAIL: -mips changed {name}"

print("OK: -mips gives back mip levels 1-3 and leaves the other files alone")
PY
