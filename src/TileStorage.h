/* This file is part of SpringMapConvNG (GPL v2 or later), see the LICENSE file */

#ifndef TILESTORAGE_H
#define TILESTORAGE_H
#include <list>
#include <stdint.h>
#include <stdio.h>
#include <unordered_map>
#include <vector>

class InvalidTileIndexException
{
};
class InvalidTileDataPointerException
{
};
// A tile is its 32x32 RGBA image. With levels on (SetLevels), it is the 32x32,
// 16x16, 8x8 and 4x4 RGBA images back to back, one per mip level of the .smt.
const int TILE_BYTES = 32 * 32 * 4;
const int TILE_LEVELS_BYTES = (32 * 32 + 16 * 16 + 8 * 8 + 4 * 4) * 4;

enum CompressLevels {
	COMPRESS_SHITTY = 1,
	COMPRESS_REASONABLE = 2,
	COMPRESS_INSANE = 3,
	COMPRESS_REASONABLE_BESTQUALITY = 4


};
class TileStorage
{

public:
	TileStorage();
	virtual ~TileStorage();
	uint64_t AddTile(uint8_t* data);
	void WriteToFile(FILE* f, std::vector<uint64_t>& tile_order);
	uint64_t AddTileOrGetSimiliar(uint8_t* data, float th, int compresslevel);
	// Same as above but with a checksum the caller already computed (e.g. in
	// parallel).
	uint64_t AddTileOrGetSimiliar(uint8_t* data, uint64_t checksum, float th, int compresslevel);
	// Checksum of a tile (the value used as its uid). Stateless.
	static uint64_t Checksum(const uint8_t* data, bool levels);
	uint32_t GetTileCount();
	void SetDictSize(uint32_t s);
	// Tiles carry all four mip levels instead of having levels 1-3 downscaled
	// from the 32x32 image. Set before adding any tile.
	void SetLevels(bool levels);
	void Reset();

private:
	uint64_t AddTile(uint8_t* data, uint64_t checksum); // checksum precomputed by caller
	void CompressAll();
	std::unordered_map<uint64_t, uint8_t*> m_tiles;
	std::unordered_map<uint64_t, uint8_t*> m_tiles_compressed;
	std::list<uint64_t> m_lasttiles;
	unsigned int m_dictcount;
	bool m_levels;
};

#endif // TILESTORAGE_H
