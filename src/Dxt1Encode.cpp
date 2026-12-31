/* This file is part of SpringMapConvNG (GPL v2 or later), see the LICENSE file */

#include "Dxt1Encode.h"
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <string.h>
#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include "third_party/stb_dxt.h"

static void writeBlock(uint8_t* out, int c0, int c1, uint32_t indices)
{
	out[0] = (uint8_t)c0;
	out[1] = (uint8_t)(c0 >> 8);
	out[2] = (uint8_t)c1;
	out[3] = (uint8_t)(c1 >> 8);
	for (int i = 0; i < 4; i++)
		out[4 + i] = (uint8_t)(indices >> (8 * i));
}

// One channel of a block colour as 8 bits. Green (channel 1) is stored in 6 bits,
// red and blue in 5.
static inline int expandChannel(int v, int ch)
{
	return ch == 1 ? (v << 2) | (v >> 4) : (v << 3) | (v >> 2);
}

// One channel of the colour that index stands for, rounded as decodeBC1 does.
// a and b are the block's two stored colours.
static inline int paletteValue(int index, int a, int b, bool four)
{
	if (index < 2)
		return index == 0 ? a : b;
	if (!four)
		return (a + b) / 2;
	return index == 2 ? (2 * a + b) / 3 : (a + 2 * b) / 3;
}

// Find one channel of the two stored colours, a and b, so that each index[k] stands
// for exactly values[k]. index has to run from a to b, and end on another than 0.
// Of several answers this takes the one with a and b closest together, because
// graphics cards differ most in how they mix colours that are far apart.
static bool fitChannel(const int* values, const int* index, int count, int ch, bool four, int& a, int& b)
{
	static const float four_at[4] = {0.f, 1.f, 1.f / 3, 2.f / 3}; // how far from a to b
	static const float three_at[3] = {0.f, 1.f, 1.f / 2};
	const float* at = four ? four_at : three_at;
	const int top = ch == 1 ? 63 : 31;
	const float scale = top / 255.f;
	const int last = count - 1;

	// The mixed colours are rounded, so what follows from them can be one step off
	int amin = 0, amax = top;
	if (count > 1) {
		const float slope = (values[last] - values[0]) / (at[index[last]] - at[index[0]]);
		const int guess = (int)((values[0] - at[index[0]] * slope) * scale + 0.5f);
		amin = std::max(0, guess - 1);
		amax = std::min(top, guess + 1);
	}
	int closest = INT_MAX;
	for (int i = amin; i <= amax; i++) {
		const int va = expandChannel(i, ch);
		const int guess = (int)((va + (values[last] - va) / at[index[last]]) * scale + 0.5f);
		for (int j = std::max(0, guess - 1); j <= std::min(top, guess + 1); j++) {
			const int vb = expandChannel(j, ch);
			bool same = std::abs(va - vb) < closest;
			for (int k = 0; k < count && same; k++)
				same = paletteValue(index[k], va, vb, four) == values[k];
			if (same) {
				closest = std::abs(va - vb);
				a = i;
				b = j;
			}
		}
	}
	return closest != INT_MAX;
}

static inline int colourDistance(const int* a, const int* b)
{
	return std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]);
}

// Compress a 4x4 block without any error, if that is possible. It always is for
// pixels that came out of a DXT1 block, so a decompiled map keeps its ground.
// Returns false, with out untouched, when no block gives these pixels.
static bool compressExact(uint8_t* out, const uint8_t block[64])
{
	int colours[4][3];
	int count = 0;
	int colour_of[16]; // -1 for clear
	bool clear = false;
	for (int i = 0; i < 16; i++) {
		const uint8_t* p = block + i * 4;
		if (p[3] < 128) {
			colour_of[i] = -1;
			clear = true;
			continue;
		}
		int c = 0;
		while (c < count && (colours[c][0] != p[0] || colours[c][1] != p[1] || colours[c][2] != p[2]))
			c++;
		if (c == count) {
			if (count == 4)
				return false;
			for (int ch = 0; ch < 3; ch++)
				colours[c][ch] = p[ch];
			count++;
		}
		colour_of[i] = c;
	}
	if (count == 0)
		return false;

	// The colours of a block lie on a line, in the order of their distance from
	// one end. The colour furthest from any other is an end.
	int order[4] = {0, 1, 2, 3};
	int end = 0;
	for (int c = 1; c < count; c++) {
		if (colourDistance(colours[c], colours[0]) > colourDistance(colours[end], colours[0]))
			end = c;
	}
	std::sort(order, order + count, [&](int l, int r) {
		return colourDistance(colours[l], colours[end]) < colourDistance(colours[r], colours[end]);
	});

	// Try every set of indices the colours can have. Only a three-colour block has a
	// clear index.
	for (int mode = clear ? 1 : 0; mode < 2; mode++) {
		const bool four = mode == 0;
		for (int set = 1; set < (four ? 16 : 8); set++) {
			static const int line[4] = {0, 2, 3, 1}; // the indices from a to b
			int index[4];
			int n = 0;
			for (int i = 0; i < 4; i++) {
				if (set & (1 << line[i]))
					index[n++] = line[i];
			}
			// Index 2 gives every single colour that the others give
			if (n != count || (n == 1 && index[0] != 2))
				continue;

			int a[3], b[3];
			bool found = true;
			for (int ch = 0; ch < 3 && found; ch++) {
				int values[4];
				for (int k = 0; k < count; k++)
					values[k] = colours[order[k]][ch];
				found = fitChannel(values, index, count, ch, four, a[ch], b[ch]);
			}
			if (!found)
				continue;

			// The order of the two stored colours says which kind of block it is.
			// They are only equal for a single colour, and index 2 is right in both.
			int c0 = a[0] << 11 | a[1] << 5 | a[2];
			int c1 = b[0] << 11 | b[1] << 5 | b[2];
			const bool swapped = four ? c0 < c1 : c0 > c1;
			if (swapped)
				std::swap(c0, c1);
			uint32_t index_of[4];
			for (int k = 0; k < count; k++)
				index_of[order[k]] = swapped && (four || index[k] < 2) ? index[k] ^ 1 : index[k];
			uint32_t indices = 0;
			for (int i = 0; i < 16; i++)
				indices |= (colour_of[i] < 0 ? 3 : index_of[colour_of[i]]) << (2 * i);
			writeBlock(out, c0, c1, indices);
			return true;
		}
	}
	return false;
}

// Compress a 4x4 block that has clear pixels. stb_dxt only writes four-colour
// blocks, which are always solid. A three-colour block (first colour <= second)
// has a clear index instead of the fourth colour.
static void compressClearBlock(uint8_t* out, uint8_t block[64])
{
	int sum[3] = {0, 0, 0};
	int solid = 0;
	bool clear[16];
	for (int i = 0; i < 16; i++) {
		clear[i] = block[i * 4 + 3] < 128;
		if (clear[i])
			continue;
		solid++;
		for (int ch = 0; ch < 3; ch++)
			sum[ch] += block[i * 4 + ch];
	}

	unsigned short c0 = 0;
	unsigned short c1 = 0;
	if (solid > 0) {
		// Give clear pixels the average colour so they don't affect the endpoints
		for (int i = 0; i < 16; i++) {
			for (int ch = 0; clear[i] && ch < 3; ch++)
				block[i * 4 + ch] = (uint8_t)(sum[ch] / solid);
		}
		stb__OptimizeColorsBlock(block, &c1, &c0);
		if (c0 > c1)
			std::swap(c0, c1);
	}

	uint8_t colours[3][4];
	stb__From16Bit(colours[0], c0);
	stb__From16Bit(colours[1], c1);
	for (int ch = 0; ch < 3; ch++)
		colours[2][ch] = (uint8_t)((colours[0][ch] + colours[1][ch]) / 2);

	uint32_t indices = 0;
	for (int i = 0; i < 16; i++) {
		uint32_t best = 3; // clear
		int bestdist = INT_MAX;
		for (uint32_t c = 0; !clear[i] && c < 3; c++) {
			int dist = 0;
			for (int ch = 0; ch < 3; ch++) {
				int d = int(block[i * 4 + ch]) - int(colours[c][ch]);
				dist += d * d;
			}
			if (dist < bestdist) {
				best = c;
				bestdist = dist;
			}
		}
		indices |= best << (2 * i);
	}

	writeBlock(out, c0, c1, indices);
}

void roundAlpha(uint8_t* rgba, size_t pixels)
{
	bool used = false;
	for (size_t i = 0; i < pixels && !used; i++)
		used = rgba[i * 4 + 3] >= 128;
	for (size_t i = 0; i < pixels; i++) {
		uint8_t* p = rgba + i * 4;
		if (!used || p[3] >= 128)
			p[3] = 255;
		else
			std::memset(p, 0, 4);
	}
}

void compressDXT1(const uint8_t* rgba, int w, int h, uint8_t* dst)
{
	// DevIL's ilCompressDXT treated images as having a lower-left origin, so it
	// effectively compressed them vertically flipped. The rest of the compile
	// pipeline (and every existing map) depends on that orientation, so read the
	// source rows bottom-to-top here to reproduce it exactly.
	const int bw = w / 4;
	const int bh = h / 4;
	uint8_t block[64]; // 4x4 RGBA
	for (int by = 0; by < bh; by++) {
		for (int bx = 0; bx < bw; bx++) {
			for (int py = 0; py < 4; py++) {
				int srcrow = h - 1 - (by * 4 + py);
				const uint8_t* row = rgba + (size_t)(srcrow * w + bx * 4) * 4;
				std::memcpy(&block[py * 16], row, 16);
			}
			uint8_t* out = dst + ((size_t)by * bw + bx) * 8;
			if (compressExact(out, block))
				continue;
			bool clear = false;
			for (int i = 0; i < 16; i++)
				clear |= block[i * 4 + 3] < 128;
			if (clear)
				compressClearBlock(out, block);
			else
				stb_compress_dxt_block(out, block, 0, STB_DXT_HIGHQUAL);
		}
	}
}

void downscaleHalfBox(const uint8_t* src, int w, int h, uint8_t* dst)
{
	const int dw = w / 2;
	const int dh = h / 2;
	for (int y = 0; y < dh; y++) {
		for (int x = 0; x < dw; x++) {
			const uint8_t* a = src + (size_t)((y * 2) * w + x * 2) * 4;
			const uint8_t* b = a + 4;
			const uint8_t* c = src + (size_t)((y * 2 + 1) * w + x * 2) * 4;
			const uint8_t* d = c + 4;
			uint8_t* o = dst + (size_t)(y * dw + x) * 4;
			// Average the solid pixels only, so a hole's hidden colour doesn't
			// spread. The result is solid when at least half of them are.
			const int wa = a[3] >= 128, wb = b[3] >= 128, wc = c[3] >= 128, wd = d[3] >= 128;
			const int solid = wa + wb + wc + wd;
			if (solid < 2) {
				std::memset(o, 0, 4);
				continue;
			}
			for (int ch = 0; ch < 3; ch++)
				o[ch] = (uint8_t)((a[ch] * wa + b[ch] * wb + c[ch] * wc + d[ch] * wd + solid / 2) / solid);
			o[3] = 255;
		}
	}
}

void encodeTile680(const uint8_t* rgba32x32, uint8_t out[680])
{
	uint8_t mip16[16 * 16 * 4];
	uint8_t mip8[8 * 8 * 4];
	uint8_t mip4[4 * 4 * 4];

	int p = 0;
	compressDXT1(rgba32x32, 32, 32, &out[p]);
	p += 32 / 4 * 32 / 4 * 8; // 512

	downscaleHalfBox(rgba32x32, 32, 32, mip16);
	compressDXT1(mip16, 16, 16, &out[p]);
	p += 16 / 4 * 16 / 4 * 8; // 128

	downscaleHalfBox(mip16, 16, 16, mip8);
	compressDXT1(mip8, 8, 8, &out[p]);
	p += 8 / 4 * 8 / 4 * 8; // 32

	downscaleHalfBox(mip8, 8, 8, mip4);
	compressDXT1(mip4, 4, 4, &out[p]);
	p += 8; // 4x4 -> 1 block
}

void encodeTileLevels680(const uint8_t* levels, uint8_t out[680])
{
	int p = 0;
	for (int s = 32; s >= 4; s >>= 1) {
		compressDXT1(levels, s, s, &out[p]);
		levels += s * s * 4;
		p += (s / 4) * (s / 4) * 8;
	}
}
