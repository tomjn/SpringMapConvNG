#!/usr/bin/env python3
"""Integration test for compiling pixels that came out of a compressed map.

Each 4x4 block of them has to give the same pixels again, or a map gets worse every
time it is decompiled and compiled.

The main texture has a block for every pair of greens with every set of palette
entries a block can use: one to four colours, and up to three colours with clear
pixels. Each block also gets a pair of reds and a pair of blues. The mip textures are
a random choice of the same blocks.

Checks that:
  - every pixel of every tile is the same at all four sizes
  - with REFERENCE, a mapcompile from before 1.4.5, new ground gives the same .smt,
    but for blocks that now have no error

Usage: tests/exact_blocks.py [path-to-mapcompile] [path-to-reference-mapcompile]
  (default: build/mapcompile, no reference)
"""
import os, random, struct, subprocess, sys, tempfile, zlib

mapcompile = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/mapcompile")
reference = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else None
tmp = tempfile.TemporaryDirectory()
work = tmp.name
W, H = 1024, 2048
TILES = (W // 32) * (H // 32)
LEVELS = [(0, 32), (512, 16), (640, 8), (672, 4)]   # offset in the tile, size in pixels
random.seed(7419)

def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)

def png(name, w, h, rows):
    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    data += chunk(b"IDAT", zlib.compress(b"".join(b"\x00" + r for r in rows), 1))
    data += chunk(b"IEND", b"")
    open(f"{work}/{name}.png", "wb").write(data)

def rgb565(v):
    r = v >> 11; g = (v >> 5) & 63; b = v & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)

def decode(block):
    """The four rows of a block as RGBA bytes, rounded as mapdecompile does."""
    c0, c1, bits = struct.unpack("<HHI", block)
    a, b = rgb565(c0), rgb565(c1)
    if c0 > c1:
        mixed = [[(2 * p + q) // 3 for p, q in zip(a, b)], [(p + 2 * q) // 3 for p, q in zip(a, b)]]
        col = [bytes((*c, 255)) for c in (a, b, *mixed)]
    else:
        col = [bytes((*c, 255)) for c in (a, b, [(p + q) // 2 for p, q in zip(a, b)])] + [bytes(4)]
    return [b"".join(col[(bits >> (2 * (y * 4 + x))) & 3] for x in range(4)) for y in range(4)]

def picture(name, w, h, blocks):
    rows = []
    for i in range(0, len(blocks), w // 4):
        line = blocks[i:i + w // 4]
        rows += [b"".join(b[y] for b in line) for y in range(4)]
    png(name, w, h, rows)
    return rows

def compile(name, tex, *args, binary=mapcompile):
    subprocess.run([binary, "-t", f"{work}/{tex}.png", "-th", "0", "-o", f"{work}/{name}", *args], check=True, stdout=subprocess.DEVNULL)
    smt = open(f"{work}/{name}.smt", "rb").read()
    idx = struct.unpack(f"<{TILES}i", open(f"{work}/{name}.smf", "rb").read()[-4 * TILES:])
    return smt, idx

def level_blocks(smt, idx, level):
    """Every block of the map at one size, as x, y and its 8 bytes."""
    offset, size = LEVELS[level]
    n = size // 4
    for t, tile in enumerate(idx):
        ty, tx = divmod(t, W // 32)
        for i in range(n * n):
            o = 32 + 680 * tile + offset + 8 * i
            yield tx * size + i % n * 4, ty * size + i // n * 4, smt[o:o + 8]

# Every set of palette entries: four-colour blocks, then three-colour blocks, where
# entry 3 is clear
kinds = [(four, [i for i in range(4) if s >> i & 1]) for four in (True, False) for s in range(1, 16)]
blocks = []
while len(blocks) < W * H // 16:
    four, used = kinds[len(blocks) // 4096 % len(kinds)]
    greens = len(blocks) % 4096
    reds = random.randrange(1024)
    blues = random.randrange(1024)
    c0 = (reds >> 5) << 11 | (greens >> 6) << 5 | blues >> 5
    c1 = (reds & 31) << 11 | (greens & 63) << 5 | blues & 31
    if four and c0 == c1:
        c1 ^= 1
    if four != (c0 > c1):
        c0, c1 = c1, c0
    indices = used + random.choices(used, k=16 - len(used))
    random.shuffle(indices)
    blocks.append(decode(struct.pack("<HHI", c0, c1, sum(v << (2 * k) for k, v in enumerate(indices)))))

pictures = [picture("old0", W, H, blocks)]
for level in (1, 2, 3):
    w, h = W >> level, H >> level
    pictures.append(picture(f"old{level}", w, h, random.sample(blocks, w * h // 16)))
smt, idx = compile("old", "old0", "-mip1", f"{work}/old1.png", "-mip2", f"{work}/old2.png", "-mip3", f"{work}/old3.png")
for level, rows in enumerate(pictures):
    wrong = 0
    total = 0
    for x, y, block in level_blocks(smt, idx, level):
        total += 1
        wrong += decode(block) != [rows[y + k][x * 4:x * 4 + 16] for k in range(4)]
    assert wrong == 0, f"FAIL: {wrong} of {total} blocks of level {level} changed"
print(f"OK: {len(blocks)} blocks of {len(kinds)} kinds keep every pixel, and so do the mip textures")

if reference:
    # Ground with grain, and squares of flat colour that a block may or may not hold
    def ground(x, y):
        if (x // 64 + y // 64) % 4 == 0:
            return (x // 4 % 256, y // 4 % 256, (x // 4 + y // 4) % 256, 255)
        grain = random.randrange(12)
        return (90 + x // 32 + grain, 70 + y // 32 + grain, 40 + (x ^ y) // 64 + grain, 255)
    rows = [b"".join(bytes(ground(x, y)) for x in range(W)) for y in range(H)]
    png("new", W, H, rows)
    smt, idx = compile("new", "new")
    ref_smt, ref_idx = compile("ref", "new", binary=reference)
    assert idx == ref_idx, "FAIL: the tiles of new ground are in another order than the reference build's"
    changed = 0
    for (x, y, block), (_, _, ref) in zip(level_blocks(smt, idx, 0), level_blocks(ref_smt, ref_idx, 0)):
        if block != ref:
            changed += 1
            assert decode(block) == [rows[y + k][x * 4:x * 4 + 16] for k in range(4)], f"FAIL: the block at {x},{y} differs from the reference build's and has an error"
    print(f"OK: {changed} of {len(blocks)} blocks of new ground differ from the reference build's, all without error")
