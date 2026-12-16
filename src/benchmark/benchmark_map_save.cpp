// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2024 Luanti Authors

// Benchmarks the block-iteration strategy used by ServerMap::save().
//
// Before the fix: every sector's blocks were copied into a temporary
//   MapBlockVect (one vector allocation + N pointer push_backs per sector),
//   then that vector was iterated.
// After the fix: the sector's block map is iterated directly through a const
//   reference, with no intermediate copy.
//
// Both cases measure the OLD strategy ("..._copy") and the NEW strategy
// ("..._direct") in the same run, so they can be compared directly.
//
// NOTE: scanSave() mirrors the loop in src/servermap.cpp (ServerMap::save).
// If that loop changes, update scanSave() below to match.

#include "catch.h"
#include "dummygamedef.h"
#include "map.h"
#include "mapsector.h"
#include "mapblock.h"
#include "modifiedstate.h"
#include "servermap.h"
#include "database/database-sqlite3.h"
#include "filesys.h"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// Same block-creation helper as benchmark_map.cpp: builds a real
// Map/MapSector/MapBlock structure without a database or filesystem.
class TestMap : public Map {
public:
	TestMap(IGameDef *gamedef) : Map(gamedef) {}

	MapBlock *createBlockTest(v3s16 p)
	{
		v2s16 p2d(p.X, p.Z);
		s16 block_y = p.Y;

		MapSector *sector = getSectorNoGenerate(p2d);
		if (!sector) {
			sector = new MapSector(this, p2d, m_gamedef);
			m_sectors[p2d] = sector;
		}

		MapBlock *block = sector->getBlockNoCreateNoEx(block_y);
		if (block)
			return block;

		return sector->createBlankBlock(block_y);
	}

	// Exposes the protected sector map so the scan below can iterate it the
	// same way ServerMap::save() does.
	const std::unordered_map<v2s16, MapSector*> &benchSectors() const
	{
		return m_sectors;
	}
};

static void fillMap(TestMap &map, s16 n)
{
	for (s16 z = 0; z < n; z++)
		for (s16 y = 0; y < n; y++)
			for (s16 x = 0; x < n; x++)
				map.createBlockTest(v3s16(x, y, z));
}

static std::vector<v3s16> collectDirtyPositions(s16 n, u32 one_in)
{
	std::vector<v3s16> dirty;
	if (one_in == 0)
		return dirty;
	u32 i = 0;
	for (s16 z = 0; z < n; z++)
		for (s16 y = 0; y < n; y++)
			for (s16 x = 0; x < n; x++, i++)
				if (i % one_in == 0)
					dirty.emplace_back(x, y, z);
	return dirty;
}

// Marks the given positions as WRITE_NEEDED.
static void markPositions(TestMap &map, const std::vector<v3s16> &positions)
{
	for (v3s16 p : positions) {
		if (MapBlock *b = map.getBlockNoCreateNoEx(p))
			b->raiseModified(MOD_STATE_WRITE_NEEDED, MOD_REASON_SET_NODE);
	}
}

// Verbatim replica of the ServerMap::save() scan loop.
//   use_copy = true  -> old behaviour: copy blocks into a MapBlockVect per sector
//   use_copy = false -> new behaviour: iterate the sector's map directly
// If db != nullptr, every modified block is really written to it through the
// production helper ServerMap::saveBlock() (serialisation + SQLite I/O);
// otherwise modified blocks are only counted.
template <bool use_copy>
static u64 scanSave(const std::unordered_map<v2s16, MapSector*> &sectors,
		u32 save_level, MapDatabase *db, int compression_level)
{
	u64 block_count_all = 0; // Number of blocks in memory
	u64 block_count = 0;     // Number of blocks that would be saved

	auto handle_block = [&](MapBlock *block) {
		block_count_all++;
		if (block->getModified() >= save_level) {
			if (db)
				ServerMap::saveBlock(block, db, compression_level);
			block_count++;
		}
	};

	for (const auto &sector_it : sectors) {
		if (use_copy) {
			MapSector *sector = sector_it.second;

			MapBlockVect blocks;
			sector->getBlocks(blocks);

			for (MapBlock *block : blocks)
				handle_block(block);
		} else {
			const MapSector *sector = sector_it.second;

			for (const auto &block_pair : sector->getBlocks())
				handle_block(block_pair.second.get());
		}
	}

	// Combine both counters so the optimizer cannot elide the work.
	return block_count_all * 1000003ull + block_count;
}

#define BENCH_SCAN_ONLY(_label, _use_copy, _n, _one_in) \
	BENCHMARK_ADVANCED(_label)(Catch::Benchmark::Chronometer meter) { \
		DummyGameDef gamedef; \
		TestMap map(&gamedef); \
		fillMap(map, _n); \
		markPositions(map, collectDirtyPositions(_n, _one_in)); \
		const auto &sectors = map.benchSectors(); \
		meter.measure([&] { \
			return scanSave<_use_copy>(sectors, MOD_STATE_WRITE_NEEDED, nullptr, -1); \
		}); \
	};

} // namespace

TEST_CASE("benchmark_map_save_scan") {
	// n x n x n blocks => n*n sectors. Peak memory ~ n^3 * 16 KiB (blank blocks).
	// "_copy" = behaviour before the fix, "_direct" = behaviour after the fix.
	BENCH_SCAN_ONLY("save_scan_copy_n12", true, 12, 20)   //  1728 blocks, 144 sectors
	BENCH_SCAN_ONLY("save_scan_direct_n12", false, 12, 20)
	BENCH_SCAN_ONLY("save_scan_copy_n16", true, 16, 20)   //  4096 blocks, 256 sectors
	BENCH_SCAN_ONLY("save_scan_direct_n16", false, 16, 20)
	BENCH_SCAN_ONLY("save_scan_copy_n20", true, 20, 20)   //  8000 blocks, 400 sectors
	BENCH_SCAN_ONLY("save_scan_direct_n20", false, 20, 20)
}
