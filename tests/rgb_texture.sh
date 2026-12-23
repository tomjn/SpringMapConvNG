#!/usr/bin/env bash
# Integration test for loading pictures that have no alpha channel. mapcompile
# turns them into RGBA itself, because DevIL crashes on large ones.
#
# Checks that the same picture gives the same .smt and .smf whether it is saved as
# RGBA, RGB, 16-bit RGB or BGR.
#
# Usage: tests/rgb_texture.sh [path-to-mapcompile]   (default: build/mapcompile)
set -euo pipefail

MAPCOMPILE="${1:-build/mapcompile}"
if [ ! -x "$MAPCOMPILE" ]; then
	echo "mapcompile not found/executable at: $MAPCOMPILE" >&2
	exit 2
fi
MAPCOMPILE="$(cd "$(dirname "$MAPCOMPILE")" && pwd)/$(basename "$MAPCOMPILE")"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

python3 - "$WORK" "$MAPCOMPILE" <<'PY'
import os, struct, subprocess, sys, zlib
work, mapcompile = sys.argv[1:]

def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)

def png(name, w, depth, colour_type, rows):
    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", w, len(rows), depth, colour_type, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(b"".join(b"\x00" + r for r in rows), 1))
    data += chunk(b"IEND", b"")
    open(f"{work}/{name}", "wb").write(data)

def tga(name, w, rows):
    head = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, w, len(rows), 24, 0x20)   # top row first
    open(f"{work}/{name}", "wb").write(head + b"".join(rows))

def interleave(*channels):
    out = bytearray(len(channels) * len(channels[0]))
    for i, c in enumerate(channels):
        out[i::len(channels)] = c
    return bytes(out)

def save(prefix, w, h):
    # Red, green and blue differ, so a swapped channel or a flipped picture shows up
    planes = [(bytes((x // 8 + y // 16) & 255 for x in range(w)),
               bytes((x * 3 + y) >> 5 & 255 for x in range(w)),
               bytes((x ^ y) >> 2 & 255 for x in range(w))) for y in range(h)]
    solid, low = b"\xff" * w, bytes(x * 37 & 255 for x in range(w))
    png(f"{prefix}_rgba.png", w, 8, 6, [interleave(r, g, b, solid) for r, g, b in planes])
    png(f"{prefix}_rgb.png", w, 8, 2, [interleave(r, g, b) for r, g, b in planes])
    png(f"{prefix}_rgb16.png", w, 16, 2, [interleave(r, low, g, low, b, low) for r, g, b in planes])
    tga(f"{prefix}_bgr.tga", w, [interleave(b, g, r) for r, g, b in planes])

save("tex", 2048, 1024)
save("mini", 1024, 1024)

def compile(kind):
    out = f"{work}/{kind}"
    os.mkdir(out)
    subprocess.run([mapcompile, "-t", f"{work}/tex_{kind}", "-minimap", f"{work}/mini_{kind}", "-o", "map"], cwd=out, check=True, stdout=subprocess.DEVNULL)
    return [open(f"{out}/map.{ext}", "rb").read() for ext in ("smt", "smf")]

want = compile("rgba.png")
for kind in ("rgb.png", "rgb16.png", "bgr.tga"):
    for ext, a, b in zip(("smt", "smf"), want, compile(kind)):
        assert a == b, f"FAIL: the .{ext} from {kind} differs from the RGBA picture's"
print("OK: RGB, 16-bit RGB and BGR pictures compile to the same map as RGBA")
PY
