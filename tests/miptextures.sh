#!/usr/bin/env bash
# Integration test for the -mip1/-mip2/-mip3 mip level textures.
# Compiles a 128x128 map (1024x1024 texture) whose texture is dark grey on top
# and light grey below, with:
#   -mip1 at its exact size (512x512): red on the left, green on the right
#   -mip2 at twice its size (512x512, so it is scaled): blue on top, yellow below
#   no -mip3, so level 3 is shrunk from level 2
# Then checks:
#   - 4 tiles: mip 1 splits left from right even though level 0 is the same
#   - every level of every tile has the colour its images give it, so the mip
#     textures line up with the main texture and level 3 follows level 2
#   - without the mip flags the same texture gives 2 tiles
#
# Usage: tests/miptextures.sh [path-to-mapcompile]   (default: build/mapcompile)
set -euo pipefail

MAPCOMPILE="${1:-build/mapcompile}"
if [ ! -x "$MAPCOMPILE" ]; then
	echo "mapcompile not found/executable at: $MAPCOMPILE" >&2
	exit 2
fi
MAPCOMPILE="$(cd "$(dirname "$MAPCOMPILE")" && pwd)/$(basename "$MAPCOMPILE")"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

python3 - "$WORK" <<'PY'
import sys, zlib, struct
work = sys.argv[1]
def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
def png(path, w, h, pixel):
    rows = b"".join(b"\x00" + b"".join(bytes(pixel(x, y)) for x in range(w)) for y in range(h))
    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(rows, 9))
    data += chunk(b"IEND", b"")
    open(path, "wb").write(data)
png(f"{work}/tex.png", 1024, 1024, lambda x, y: (64, 64, 64) if y < 512 else (192, 192, 192))
png(f"{work}/mip1.png", 512, 512, lambda x, y: (255, 0, 0) if x < 256 else (0, 255, 0))
png(f"{work}/mip2.png", 512, 512, lambda x, y: (0, 0, 255) if y < 256 else (255, 255, 0))
PY

"$MAPCOMPILE" -t "$WORK/tex.png" -mip1 "$WORK/mip1.png" -mip2 "$WORK/mip2.png" -ct 4 -th 0.8 -o "$WORK/mips" >/dev/null
"$MAPCOMPILE" -t "$WORK/tex.png" -ct 4 -th 0.8 -o "$WORK/plain" >/dev/null

python3 - "$WORK" <<'PY'
import sys, struct
work = sys.argv[1]

def rgb565(v):
    r = (v >> 11) & 0x1f; g = (v >> 5) & 0x3f; b = v & 0x1f
    return ((r*255+15)//31, (g*255+31)//63, (b*255+15)//31)

def decode_dxt1(data, w, h):
    i = 0
    px = [[None]*w for _ in range(h)]
    for byo in range(0, h, 4):
        for bxo in range(0, w, 4):
            c0 = data[i] | (data[i+1] << 8)
            c1 = data[i+2] | (data[i+3] << 8)
            bits = data[i+4] | (data[i+5] << 8) | (data[i+6] << 16) | (data[i+7] << 24)
            i += 8
            col = [rgb565(c0), rgb565(c1)]
            if c0 > c1:
                col.append(tuple((2*col[0][k] + col[1][k])//3 for k in range(3)))
                col.append(tuple((col[0][k] + 2*col[1][k])//3 for k in range(3)))
            else:
                col.append(tuple((col[0][k] + col[1][k])//2 for k in range(3)))
                col.append((0, 0, 0))
            for py in range(4):
                for pxx in range(4):
                    px[byo+py][bxo+pxx] = col[(bits >> (2*(py*4 + pxx))) & 3]
    return [p for row in px for p in row]

def near(p, want):
    return all(abs(a - b) <= 12 for a, b in zip(p, want))

def load(name):
    smt = open(f"{work}/{name}.smt", "rb").read()
    num = struct.unpack_from("<i", smt, 20)[0]
    assert len(smt) == 32 + 680 * num, f"FAIL: {name}.smt is {len(smt)} bytes for {num} tiles"
    smf = open(f"{work}/{name}.smf", "rb").read()
    n = 32 * 32
    idx = struct.unpack(f"<{n}i", smf[len(smf) - n*4:])
    return num, smt, idx

num, smt, idx = load("plain")
assert num == 2, f"FAIL: without mip textures expected 2 tiles, got {num}"

num, smt, idx = load("mips")
assert num == 4, f"FAIL: with mip textures expected 4 tiles, got {num}"

GREY = {True: (64, 64, 64), False: (192, 192, 192)}       # top half?
MIP1 = {True: (255, 0, 0), False: (0, 255, 0)}           # left half?
MIP2 = {True: (0, 0, 255), False: (255, 255, 0)}         # top half?
LEVELS = [(0, 32), (512, 16), (640, 8), (672, 4)]
# Level 0 says whether a tile is from the top of the PNG. The mip levels must agree.
for y in range(32):
    for x in range(32):
        t = idx[y * 32 + x]
        tile = smt[32 + 680 * t: 32 + 680 * (t + 1)]
        lv = [decode_dxt1(tile[o:o + max(8, d*d//2)], d, d) for o, d in LEVELS]
        top = near(lv[0][0], GREY[True])
        left = x < 16
        assert all(near(p, GREY[top]) for p in lv[0]), f"FAIL: tile ({x},{y}) level 0 is not one grey"
        assert all(near(p, MIP1[left]) for p in lv[1]), f"FAIL: tile ({x},{y}) level 1 {lv[1][0]} != {MIP1[left]}"
        assert all(near(p, MIP2[top]) for p in lv[2]), f"FAIL: tile ({x},{y}) level 2 {lv[2][0]} != {MIP2[top]} (mip texture upside down against the main texture?)"
        assert all(near(p, MIP2[top]) for p in lv[3]), f"FAIL: tile ({x},{y}) level 3 {lv[3][0]} was not shrunk from level 2"

print("OK: mip textures give 4 tiles (2 without), each level has its image's colour, level 3 shrinks from level 2")
PY
