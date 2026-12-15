#!/usr/bin/env bash
# Regression test for a minimap at the very end of the .smf (tomjn/coilbox#6053).
# Spring stores 699048 bytes of minimap. Some maps put it last in the file, so
# mapdecompile must not read past those bytes. Checks that:
#   - a map whose minimap ends the file decompiles, with the same minimap.png
#   - the same map cut short by one byte fails with a message and exit code 1,
#     not an abort
#
# Usage: tests/decompile_minimap_at_end.sh [mapcompile] [mapdecompile]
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

python3 - "$WORK/tex.png" <<'PY'
import sys, zlib, struct
W = H = 1024
raw = b"".join(b"\x00" + b"".join(bytes((x // 4, y // 4, (x ^ y) & 0xff)) for x in range(W)) for y in range(H))
def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
png = b"\x89PNG\r\n\x1a\n"
png += chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
png += chunk(b"IDAT", zlib.compress(raw, 9))
png += chunk(b"IEND", b"")
open(sys.argv[1], "wb").write(png)
PY

"$MAPCOMPILE" -t "$WORK/tex.png" -o "$WORK/map" -ct 4 >/dev/null

mkdir "$WORK/orig" "$WORK/end" "$WORK/short"
cp "$WORK/map.smf" "$WORK/map.smt" "$WORK/orig/"
cp "$WORK/map.smt" "$WORK/end/"
cp "$WORK/map.smt" "$WORK/short/"

# Copy the minimap to the end of the file and point the header at the copy.
python3 - "$WORK/map.smf" "$WORK/end/map.smf" "$WORK/short/map.smf" <<'PY'
import sys, struct
MINIMAP_SIZE = 699048
data = bytearray(open(sys.argv[1], "rb").read())
ptr = struct.unpack_from("<i", data, 64)[0]   # SMFHeader.minimapPtr
minimap = data[ptr:ptr + MINIMAP_SIZE]
struct.pack_into("<i", data, 64, len(data))
data += minimap
open(sys.argv[2], "wb").write(data)
open(sys.argv[3], "wb").write(data[:-1])
PY

"$MAPDECOMPILE" -directory "$WORK/orig" -mapfile map.smf >/dev/null
"$MAPDECOMPILE" -directory "$WORK/end" -mapfile map.smf >/dev/null
cmp "$WORK/orig/minimap.png" "$WORK/end/minimap.png" || { echo "FAIL: minimap.png differs when the minimap ends the file" >&2; exit 1; }

status=0
"$MAPDECOMPILE" -directory "$WORK/short" -mapfile map.smf >/dev/null 2>"$WORK/short.err" || status=$?
if [ "$status" -ne 1 ]; then
	echo "FAIL: a truncated map exits with $status, expected 1" >&2
	exit 1
fi
grep -q "is not a valid .smf file, or it is truncated" "$WORK/short.err" || { echo "FAIL: no message for a truncated map" >&2; exit 1; }

echo "OK: a minimap at the end of the file decompiles, and a truncated map fails cleanly"
