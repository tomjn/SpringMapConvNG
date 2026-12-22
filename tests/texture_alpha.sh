#!/usr/bin/env bash
# Integration test for transparent pixels in the main texture. The engine's
# voidGround option cuts a hole in the ground where a tile pixel is clear.
#
# Checks that:
#   - a clear square is clear in the right tiles at all four sizes, for every -ct,
#     and pixels around it keep their colour
#   - tiles that differ but all have a clear last pixel stay different
#   - tiles whose alpha differs never merge, however high -th is
#   - alpha is rounded to clear (under 128) or solid
#   - a texture that is clear everywhere has an unused alpha channel, so is solid
#   - -mip1 textures keep their own alpha
#   - a clear square in the minimap image changes nothing
#   - solid textures give the same .smt with and without an alpha channel, and the
#     same bytes as REFERENCE when that is given
#
# Usage: tests/texture_alpha.sh [path-to-mapcompile] [path-to-reference-mapcompile]
#   (default: build/mapcompile, no reference)
set -euo pipefail

MAPCOMPILE="${1:-build/mapcompile}"
REFERENCE="${2:-}"
for bin in "$MAPCOMPILE" ${REFERENCE:+"$REFERENCE"}; do
	if [ ! -x "$bin" ]; then
		echo "mapcompile not found/executable at: $bin" >&2
		exit 2
	fi
done
MAPCOMPILE="$(cd "$(dirname "$MAPCOMPILE")" && pwd)/$(basename "$MAPCOMPILE")"
if [ -n "$REFERENCE" ]; then
	REFERENCE="$(cd "$(dirname "$REFERENCE")" && pwd)/$(basename "$REFERENCE")"
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

python3 - "$WORK" "$MAPCOMPILE" "$REFERENCE" <<'PY'
import struct, subprocess, sys, zlib
from concurrent.futures import ThreadPoolExecutor
work, mapcompile, reference = sys.argv[1:]
N = 1024
LEVELS = [(0, 32), (512, 16), (640, 8), (672, 4)]   # offset in the tile, size in pixels

def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)

def png(name, size, pixel, alpha=True):
    rows = b"".join(b"\x00" + b"".join(bytes(pixel(x, y)) for x in range(size)) for y in range(size))
    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6 if alpha else 2, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(rows, 1))
    data += chunk(b"IEND", b"")
    open(f"{work}/{name}.png", "wb").write(data)

def rgb565(v):
    r = v >> 11; g = (v >> 5) & 63; b = v & 31
    return ((r * 255 + 15) // 31, (g * 255 + 31) // 63, (b * 255 + 15) // 31, 255)

def decode(data, size):
    px = [[None] * size for _ in range(size)]
    for i in range(0, len(data), 8):
        c0, c1, bits = struct.unpack_from("<HHI", data, i)
        a, b = rgb565(c0), rgb565(c1)
        if c0 > c1:
            col = [a, b, tuple((2 * p + q) // 3 for p, q in zip(a, b)), tuple((p + 2 * q) // 3 for p, q in zip(a, b))]
        else:
            col = [a, b, tuple((p + q) // 2 for p, q in zip(a, b)), (0, 0, 0, 0)]
        by, bx = divmod(i // 8, size // 4)
        for k in range(16):
            px[by * 4 + k // 4][bx * 4 + k % 4] = col[(bits >> (2 * k)) & 3]
    return px

def compile(name, tex, *args, binary=mapcompile):
    subprocess.run([binary, "-t", f"{work}/{tex}.png", "-o", f"{work}/{name}", *map(str, args)], check=True, stdout=subprocess.DEVNULL)
    return name

def smt(name):
    return open(f"{work}/{name}.smt", "rb").read()

def tiles(name):
    data = smt(name)
    n = struct.unpack_from("<i", data, 20)[0]
    assert n > 0 and len(data) == 32 + 680 * n, f"FAIL: {name}.smt is {len(data)} bytes for {n} tiles"
    out = []
    for i in range(n):
        t = data[32 + 680 * i:32 + 680 * (i + 1)]
        out.append([decode(t[o:o + s * s // 2], s) for o, s in LEVELS])
    idx = struct.unpack("<1024i", open(f"{work}/{name}.smf", "rb").read()[-4096:])
    return out, idx

def near(p, want, tol=12):
    return all(abs(a - b) <= tol for a, b in zip(p, want))

def tile_of(x, y):
    return (y // 32) * 32 + x // 32

# A square that starts and ends inside tiles, on an 8 pixel grid so that every
# size of tile can show its edge exactly. Its hidden colour is far from the ground's.
X0, X1, Y0, Y1 = 264, 520, 136, 344
inside = lambda x, y: X0 <= x < X1 and Y0 <= y < Y1
GROUND = (96, 144, 64)
png("hole", N, lambda x, y: (255, 0, 255, 0) if inside(x, y) else (*GROUND, 255))
png("mip1", N // 2, lambda x, y: (0, 0, 0, 0) if inside(x * 2, y * 2) else (200, 40, 40, 255))

# Every tile has its own colour and a clear last pixel. DXT1 rows are top down,
# mapcompile hashes tiles bottom up, so clear both right hand corners.
corner = lambda x, y: x % 32 == 31 and y % 32 in (0, 31)
colour = lambda x, y: ((x // 32) * 8, (y // 32) * 8, 128)
png("corners", N, lambda x, y: (0, 0, 0, 0) if corner(x, y) else (*colour(x, y), 255))

# One tile with a single clear pixel in the middle of solid ground
png("pinhole", N, lambda x, y: (*GROUND, 0 if (x, y) == (490, 490) else 255))
# Alpha on either side of the rounding point, left and right
png("between", N, lambda x, y: (*GROUND, 127 if x < 512 else 128))
png("allclear", N, lambda x, y: (*GROUND, 0))

noise = lambda x, y: ((x * 7 + y * 3) & 255, (x * y >> 4) & 255, (x ^ y) & 255)
png("solid_rgb", N, noise, alpha=False)
png("solid_rgba", N, lambda x, y: (*noise(x, y), 255))
png("flat_rgb", N, lambda x, y: ((x // 64) * 2, (y // 64) * 2, 0), alpha=False)
png("minimap_solid", N, noise, alpha=False)
png("minimap_hole", N, lambda x, y: (*noise(x, y), 0 if inside(x, y) else 255))

jobs = []
for ct in (1, 2, 3, 4):
    jobs.append((f"hole{ct}", "hole", "-ct", ct))
    jobs.append((f"corners{ct}", "corners", "-ct", ct, "-th", 0))
    jobs.append((f"pinhole{ct}", "pinhole", "-ct", ct, "-th", 1000))
    for tex in ("solid_rgb", "solid_rgba", "flat_rgb"):
        jobs.append((f"{tex}{ct}", tex, "-ct", ct))
jobs.append(("between", "between"))
jobs.append(("allclear", "allclear"))
jobs.append(("mips", "hole", "-mip1", f"{work}/mip1.png"))
jobs.append(("mm_solid", "solid_rgb", "-minimap", f"{work}/minimap_solid.png"))
jobs.append(("mm_hole", "solid_rgb", "-minimap", f"{work}/minimap_hole.png"))
with ThreadPoolExecutor(4) as pool:
    list(pool.map(lambda j: compile(*j), jobs))

def check_hole(name, mip1=GROUND, below=GROUND):
    out, idx = tiles(name)
    for ty in range(32):
        for tx in range(32):
            for level, (_, s) in enumerate(LEVELS):
                step = 32 // s
                want_solid = GROUND if level == 0 else mip1 if level == 1 else below
                for y in range(s):
                    for x in range(s):
                        p = out[idx[ty * 32 + tx]][level][y][x]
                        want = (0, 0, 0, 0) if inside(tx * 32 + x * step, ty * 32 + y * step) else (*want_solid, 255)
                        assert near(p, want), f"FAIL: {name} tile ({tx},{ty}) level {level} pixel ({x},{y}) is {p}, wanted {want}"

for ct in (1, 2, 3, 4):
    check_hole(f"hole{ct}")

    out, idx = tiles(f"corners{ct}")
    assert len(out) == 1024, f"FAIL: -ct {ct} kept {len(out)} of 1024 different tiles with a clear last pixel"
    for i, t in enumerate(idx):
        p = out[t][0][16][16]
        assert near(p, (*colour(i % 32 * 32, i // 32 * 32), 255)), f"FAIL: -ct {ct} tile {i} has another tile's picture: {p}"
        assert out[t][0][0][31][3] == 0 and out[t][0][31][31][3] == 0, f"FAIL: -ct {ct} tile {i} lost its clear corners"

    out, idx = tiles(f"pinhole{ct}")
    hole = tile_of(490, 490)
    clear = [i for i in range(1024) if any(p[3] == 0 for row in out[idx[i]][0] for p in row)]
    assert clear == [hole], f"FAIL: -ct {ct} -th 1000 has clear pixels in tiles {clear}, wanted [{hole}]"

    assert smt(f"solid_rgb{ct}") == smt(f"solid_rgba{ct}"), f"FAIL: -ct {ct} a solid alpha channel changed the .smt"

out, idx = tiles("between")
assert all(p[3] == 0 for lv in out[idx[0]] for row in lv for p in row), "FAIL: alpha 127 is not clear"
assert all(p[3] == 255 for lv in out[idx[31]] for row in lv for p in row), "FAIL: alpha 128 is not solid"

out, idx = tiles("allclear")
assert all(near(p, (*GROUND, 255)) for t in out for lv in t for row in lv for p in row), "FAIL: a texture with an unused alpha channel is not solid"

check_hole("mips", mip1=(200, 40, 40), below=(200, 40, 40))

def minimap(name):
    d = open(f"{work}/{name}.smf", "rb").read()
    p = struct.unpack_from("<i", d, 64)[0]   # SMFHeader.minimapPtr
    return d[p:p + 699048]
assert any(minimap("mm_solid")), "FAIL: the minimap is empty"
assert minimap("mm_hole") == minimap("mm_solid"), "FAIL: alpha in the minimap image changed the minimap"

print("OK: clear pixels reach the right tiles at every size and -ct, solid textures and the minimap stay solid")

if reference:
    jobs = [j for j in jobs if "solid" in j[1] or "flat" in j[1]]
    with ThreadPoolExecutor(4) as pool:
        list(pool.map(lambda j: compile("ref_" + j[0], *j[1:], binary=reference), jobs))
    for j in jobs:
        assert smt("ref_" + j[0]) == smt(j[0]), f"FAIL: {j[0]}.smt differs from the reference build's"
    assert minimap("ref_mm_solid") == minimap("mm_solid"), "FAIL: the minimap differs from the reference build's"
    print(f"OK: {len(jobs)} solid compiles match the reference build byte for byte")
PY
