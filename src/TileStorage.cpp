/* This file is part of SpringMapConvNG (GPL v2 or later), see the LICENSE file */

#include "TileStorage.h"
#include "CRC.h"
#include "Dxt1Encode.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iostream>
#include <math.h>
#include <sstream>
#include <stdlib.h>
#include <thread>

inline uint64_t tilechecksum(uint8_t* data, int bytes)
{
	uint64_t r = 0;
	for (int x = 0; x < bytes; x++) {
		r += data[x] * 63018038201L * x * x;
		r ^= 13091204281L;
		r *= 13091204281L * x;
		r *= 108086391056891903ULL * data[x];
	}
	Crc32 c;
	c.AddData(data, bytes);
	r *= c.GetCrc32();
	return r;
}

// 64-bit FNV-1a
static uint64_t fnv1a(const uint8_t* data, int bytes)
{
	uint64_t h = 14695981039346656037ULL;
	for (int i = 0; i < bytes; i++) {
		h ^= data[i];
		h *= 1099511628211ULL;
	}
	return h;
}

static bool hasClearPixel(const uint8_t* data, int bytes)
{
	for (int i = 3; i < bytes; i += 4) {
		if (data[i] == 0)
			return true;
	}
	return false;
}

static bool sameAlpha(const uint8_t* t1, const uint8_t* t2, int bytes)
{
	int diff = 0;
	for (int i = 3; i < bytes; i += 4)
		diff |= t1[i] ^ t2[i];
	return diff == 0;
}

inline float leveldiff(const uint8_t* t1, const uint8_t* t2, int bytes)
{
	// Integer reduction: branchless and auto-vectorizable. All addends are exact
	// integers and the max sum (4096*255) is well below 2^24, so this is
	// bit-identical to the original float accumulation regardless of SIMD ordering.
	int total = 0;
	for (int i = 0; i < bytes; i++) {
		int d = int(t1[i]) - int(t2[i]);
		d = d < 0 ? -d : d;
		total += d < 30 ? d : 255; // A point that is VERY different must not be reused
	}
	return float(total) / (float(bytes) * 10.0f);
}

// With levels, a tile is as different as its most different level, so tiles
// that match up close but not from a distance are kept apart. Tiles with
// different holes are never alike.
inline float tilediff(uint8_t* t1, uint8_t* t2, bool levels)
{
	float diff = leveldiff(t1, t2, TILE_BYTES);
	if (levels) {
		int p = TILE_BYTES;
		for (int s = 16; s >= 4; s >>= 1) {
			diff = std::max(diff, leveldiff(t1 + p, t2 + p, s * s * 4));
			p += s * s * 4;
		}
	}
	if (!sameAlpha(t1, t2, levels ? TILE_LEVELS_BYTES : TILE_BYTES))
		return INFINITY;
	return diff;
}

TileStorage::TileStorage()
{
	Reset();
	m_dictcount = 64;
	m_levels = false;
}

TileStorage::~TileStorage()
{
	Reset();
}
void TileStorage::Reset()
{
	for (std::unordered_map<uint64_t, uint8_t*>::iterator it = m_tiles.begin(); it != m_tiles.end(); it++) {
		if (m_tiles_compressed.find((*it).first) != m_tiles_compressed.end()) {
			delete[] m_tiles_compressed[(*it).first];
		}
		delete[] (*it).second;
	}
	m_tiles.clear();
	m_lasttiles.clear();
	m_tiles_compressed.clear();
}

uint64_t TileStorage::AddTile(uint8_t* data)
{
	return AddTile(data, Checksum(data, m_levels));
}
uint64_t TileStorage::AddTile(uint8_t* data, uint64_t checksum)
{
	if (m_tiles.find(checksum) != m_tiles.end()) {
		std::cerr << "Duplicate tile detected, dropping!" << std::endl;
		return checksum;
	}
	const int bytes = m_levels ? TILE_LEVELS_BYTES : TILE_BYTES;
	uint8_t* data_copy = new uint8_t[bytes];
	memcpy(data_copy, data, bytes);
	m_tiles.insert(std::pair<uint64_t, uint8_t*>(checksum, data_copy));
	m_lasttiles.push_back(checksum);
	if (m_lasttiles.size() > m_dictcount)
		m_lasttiles.pop_front();
	return checksum;
}
void TileStorage::CompressAll()
{
	// Snapshot the unique tiles still needing compression, capturing each raw
	// data pointer up front so the parallel workers below only read from stable
	// pointers and never touch the shared maps.
	struct Job {
		uint64_t uid;
		const uint8_t* src;
	};
	std::vector<Job> todo;
	todo.reserve(m_tiles.size());
	for (std::unordered_map<uint64_t, uint8_t*>::iterator it = m_tiles.begin(); it != m_tiles.end(); it++) {
		if (m_tiles_compressed.find((*it).first) == m_tiles_compressed.end()) {
			Job j = {(*it).first, (*it).second};
			todo.push_back(j);
		}
	}
	if (todo.empty())
		return;

	std::vector<uint8_t*> results(todo.size(), NULL);

	// Each tile compresses independently (stb_dxt is thread-safe and stateless),
	// so fan the work out across cores. Workers write only to their own result
	// slot; the maps are updated single-threaded afterwards.
	unsigned hw = std::thread::hardware_concurrency();
	if (hw == 0)
		hw = 1;
	size_t nthreads = std::min<size_t>(hw, todo.size());
	std::atomic<size_t> next(0);
	const bool levels = m_levels;
	auto worker = [&todo, &results, &next, levels]() {
		for (;;) {
			size_t i = next.fetch_add(1);
			if (i >= todo.size())
				break;
			uint8_t* buf = new uint8_t[680];
			if (levels)
				encodeTileLevels680(todo[i].src, buf);
			else
				encodeTile680(todo[i].src, buf);
			results[i] = buf;
		}
	};
	std::vector<std::thread> pool;
	for (size_t t = 0; t < nthreads; t++)
		pool.push_back(std::thread(worker));
	for (size_t t = 0; t < pool.size(); t++)
		pool[t].join();

	for (size_t i = 0; i < todo.size(); i++)
		m_tiles_compressed[todo[i].uid] = results[i];
}
void TileStorage::SetDictSize(uint32_t s)
{
	m_dictcount = s;
}
void TileStorage::SetLevels(bool levels)
{
	m_levels = levels;
}

void TileStorage::WriteToFile(FILE* f, std::vector<uint64_t>& tile_order)
{
	char magic[16];
	strcpy(magic, "spring tilefile");
	int version = 1;
	int numtiles = GetTileCount();
	int tileSize = 32;
	int compressionType = 1;
	fwrite(magic, 16, 1, f);
	fwrite(&version, 4, 1, f);
	fwrite(&numtiles, 4, 1, f);
	fwrite(&tileSize, 4, 1, f);
	fwrite(&compressionType, 4, 1, f);
	for (std::vector<uint64_t>::const_iterator it = tile_order.begin(); it != tile_order.end(); it++) {
		if (m_tiles_compressed.find(*it) == m_tiles_compressed.end()) {
			CompressAll();
		}
		if (m_tiles_compressed.find(*it) == m_tiles_compressed.end()) {
			throw InvalidTileIndexException();
		}
		fwrite(m_tiles_compressed[*it], 680, 1, f);
	}
	fflush(f);
}
uint64_t TileStorage::Checksum(const uint8_t* data, bool levels)
{
	const int bytes = levels ? TILE_LEVELS_BYTES : TILE_BYTES;
	// tilechecksum multiplies by every byte, so it is 0 for any tile whose last
	// pixel is clear. Solid tiles keep it because -ct 3 searches tiles in
	// checksum order, so another hash would change which ones it merges.
	if (hasClearPixel(data, bytes))
		return fnv1a(data, bytes);
	return tilechecksum((uint8_t*)data, bytes);
}
uint64_t TileStorage::AddTileOrGetSimiliar(uint8_t* data, float th, int compresslevel)
{
	return AddTileOrGetSimiliar(data, Checksum(data, m_levels), th, compresslevel);
}
uint64_t TileStorage::AddTileOrGetSimiliar(uint8_t* data, uint64_t checksum, float th, int compresslevel)
{
	if (m_tiles.find(checksum) != m_tiles.end()) {
		// std::cout << "Debug(AddTileOrGetSimiliar): " << checksum << " already exists" << std::endl;
		return checksum;
	}
	if (compresslevel == COMPRESS_INSANE) {
		for (std::unordered_map<uint64_t, uint8_t*>::iterator it = m_tiles.begin(); it != m_tiles.end(); it++) {
			if (tilediff(data, (*it).second, m_levels) < th) {
				return (*it).first;
			}
		}
	} else if (compresslevel == COMPRESS_REASONABLE) {
		for (std::list<uint64_t>::iterator it = m_lasttiles.begin(); it != m_lasttiles.end(); it++) {
			if (tilediff(data, m_tiles.at(*it), m_levels) < th) {
				return (*it);
			}
		}


	} else if (compresslevel == COMPRESS_SHITTY) {
		// do nothing...

	} else if (compresslevel == COMPRESS_REASONABLE_BESTQUALITY) {
		float mindiff = 9999999.0f;
		uint64_t besttile = 0;
		for (std::list<uint64_t>::iterator it = m_lasttiles.begin(); it != m_lasttiles.end(); it++) {
			float diff = tilediff(data, m_tiles.at(*it), m_levels);
			if (diff < mindiff) {
				besttile = (*it);
				mindiff = diff;
			}
		}
		if (mindiff <= th)
			return besttile;
	}
	return AddTile(data, checksum);
}
uint32_t TileStorage::GetTileCount()
{
	return std::max(m_tiles_compressed.size(), m_tiles.size());
}
