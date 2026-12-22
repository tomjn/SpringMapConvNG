/* This file is part of SpringMapConvNG (GPL v2 or later), see the LICENSE file */

#include "Dxt1Encode.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <string.h>
#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include "third_party/stb_dxt.h"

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

	out[0] = (uint8_t)c0;
	out[1] = (uint8_t)(c0 >> 8);
	out[2] = (uint8_t)c1;
	out[3] = (uint8_t)(c1 >> 8);
	for (int i = 0; i < 4; i++)
		out[4 + i] = (uint8_t)(indices >> (8 * i));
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
