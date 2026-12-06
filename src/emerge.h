// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2010-2013 kwolekr, Ryan Kwolek <kwolekr@minetest.net>

#pragma once

#include <unordered_map>
#include <mutex>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <vector>
#include "network/networkprotocol.h"
#include "irr_v3d.h"
#include "util/metricsbackend.h"
#include "mapgen/mapgen.h" // for MapgenParams
#include "map.h"

#define BLOCK_EMERGE_ALLOW_GEN   (1 << 0)
#define BLOCK_EMERGE_FORCE_QUEUE (1 << 1)

#define EMERGE_DBG_OUT(x) {                            \
	if (enable_mapgen_debug_info)                      \
		infostream << "EmergeThread: " x << std::endl; \
}

class EmergeManager;
class EmergeThread;
class NodeDefManager;
class MapSettingsManager;
class BiomeManager;
class OreManager;
class DecorationManager;
class SchematicManager;
class Server;
class ModApiMapgen;
struct MapDatabaseAccessor;

// Structure containing inputs/outputs for chunk generation
struct BlockMakeData {
	MMVManip *vmanip = nullptr;
	// Global map seed
	u64 seed = 0;
	v3s16 blockpos_min;
	v3s16 blockpos_max;
	UniqueQueue<v3s16> transforming_liquid;
	const NodeDefManager *nodedef = nullptr;
	std::map<v3s16, std::vector<MapNode>> initial_border_nodes;

	BlockMakeData() = default;

	~BlockMakeData() { delete vmanip; }
};

// Result from processing an item on the emerge queue
enum EmergeAction {
	EMERGE_CANCELLED,
	EMERGE_ERRORED,
	EMERGE_FROM_MEMORY,
	EMERGE_FROM_DISK,
	EMERGE_GENERATED,
};

constexpr const char *emergeActionStrs[] = {
	"cancelled",
	"errored",
	"from_memory",
	"from_disk",
	"generated",
};

// Callback
typedef void (*EmergeCompletionCallback)(
	v3s16 blockpos, EmergeAction action, void *param);

typedef std::vector<
	std::pair<
		EmergeCompletionCallback,
		void *
	>
> EmergeCallbackList;

struct BlockEmergeData {
	u16 peer_requested;
	u16 flags;
	EmergeCallbackList callbacks;
};

class EmergeParams {
	friend class EmergeManager;
public:
	EmergeParams() = delete;
	~EmergeParams();
	DISABLE_CLASS_COPY(EmergeParams);

	const NodeDefManager *ndef; // shared
	bool enable_mapgen_debug_info;

	u32 gen_notify_on;
	const std::set<u32> *gen_notify_on_deco_ids; // shared
	const std::set<std::string> *gen_notify_on_custom; // shared

	BiomeGen *biomegen;
	BiomeManager *biomemgr;
	OreManager *oremgr;
	DecorationManager *decomgr;
	SchematicManager *schemmgr;

	inline GenerateNotifier createNotifier() const {
		return GenerateNotifier(gen_notify_on, gen_notify_on_deco_ids,
			gen_notify_on_custom);
	}

private:
	EmergeParams(EmergeManager *parent, const BiomeGen *biomegen,
		const BiomeManager *biomemgr,
		const OreManager *oremgr, const DecorationManager *decomgr,
		const SchematicManager *schemmgr);
};

class EmergeManager {
	/* The mod API needs unchecked access to allow:
	 * - using decomgr or oremgr to place decos/ores
	 * - using schemmgr to load and place schematics
	 */
	friend class ModApiMapgen;
public:
	const NodeDefManager *ndef;
	bool enable_mapgen_debug_info;

	// Generation Notify
	u32 gen_notify_on = 0;
	std::set<u32> gen_notify_on_deco_ids;
	std::set<std::string> gen_notify_on_custom;

	// Parameters passed to mapgens owned by ServerMap
	// TODO(hmmmm): Remove this after mapgen helper methods using them
	// are moved to ServerMap
	MapgenParams *mgparams;

	// Hackish workaround:
	// For now, EmergeManager must hold onto a ptr to the Map's setting manager
	// since the Map can only be accessed through the Environment, and the
	// Environment is not created until after script initialization.
	MapSettingsManager *map_settings_mgr;

	// Methods
	EmergeManager(Server *server, MetricsBackend *mb);
	~EmergeManager();
	DISABLE_CLASS_COPY(EmergeManager);

	const BiomeGen *getBiomeGen() const { return biomegen; }

	// no usage restrictions
	const BiomeManager *getBiomeManager() const { return biomemgr; }
	const OreManager *getOreManager() const { return oremgr; }
	const DecorationManager *getDecorationManager() const { return decomgr; }
	const SchematicManager *getSchematicManager() const { return schemmgr; }
	// only usable before mapgen init
	BiomeManager *getWritableBiomeManager();
	OreManager *getWritableOreManager();
	DecorationManager *getWritableDecorationManager();
	SchematicManager *getWritableSchematicManager();

	void initMapgens(MapgenParams *mgparams);
	/// @param holder non-owned reference that must stay alive
	void initMap(MapDatabaseAccessor *holder);
	/// resets the reference
	void resetMap();

	void startThreads();
	void stopThreads();

	bool enqueueBlockEmerge(
		session_t peer_id,
		v3s16 blockpos,
		bool allow_generate,
		bool ignore_queue_limits=false);

	bool enqueueBlockEmergeEx(
		v3s16 blockpos,
		session_t peer_id,
		u16 flags,
		EmergeCompletionCallback callback,
		void *callback_param);

	size_t getQueueSize();
	bool isBlockInQueue(v3s16 pos);

	Mapgen *getCurrentMapgen();

	// Mapgen helpers methods
	int getSpawnLevelAtPoint(v2s16 p);
	bool isBlockUnderground(v3s16 blockpos);

	/// @return min edge of chunk in block units
	static v3s16 getContainingChunk(v3s16 blockpos, v3s16 chunksize);

private:
	void initThreads(bool should_multithread);

	std::vector<Mapgen *> m_mapgens;
	std::vector<EmergeThread *> m_threads;
	bool m_threads_active = false;

	// Server reference
	Server *m_server = nullptr;
	// The map database
	MapDatabaseAccessor *m_db = nullptr;

	std::mutex m_queue_mutex;
	std::unordered_map<v3s16, BlockEmergeData> m_blocks_enqueued;
	std::unordered_map<session_t, u32> m_peer_queue_count;

	std::mutex m_phase_mutex;
	std::condition_variable m_phase_cv;
	bool m_phase_stopping = false;
	std::set<v3s16> m_active_chunks;
	struct Phase2Region {
		v3s16 minp;
		v3s16 maxp;
	};
	std::vector<Phase2Region> m_phase2_regions;

	bool acquireActiveChunk(v3s16 bpmin);
	void releaseActiveChunk(v3s16 bpmin);
	bool acquirePhase2Lock(v3s16 minp, v3s16 maxp);
	void releasePhase2Lock(v3s16 minp, v3s16 maxp);

	class ActiveChunkGuard {
	public:
		ActiveChunkGuard(EmergeManager *emerge, v3s16 bpmin) :
			m_emerge(emerge), m_bpmin(bpmin)
		{
			m_acquired = m_emerge->acquireActiveChunk(m_bpmin);
		}
		~ActiveChunkGuard()
		{
			if (m_acquired)
				m_emerge->releaseActiveChunk(m_bpmin);
		}
		DISABLE_CLASS_COPY(ActiveChunkGuard);
		bool acquired() const { return m_acquired; }
	private:
		EmergeManager *m_emerge;
		v3s16 m_bpmin;
		bool m_acquired = false;
	};

	class Phase2LockGuard {
	public:
		Phase2LockGuard(EmergeManager *emerge, v3s16 minp, v3s16 maxp) :
			m_emerge(emerge), m_minp(minp), m_maxp(maxp)
		{
			m_acquired = m_emerge->acquirePhase2Lock(m_minp, m_maxp);
		}
		~Phase2LockGuard()
		{
			if (m_acquired)
				m_emerge->releasePhase2Lock(m_minp, m_maxp);
		}
		DISABLE_CLASS_COPY(Phase2LockGuard);
		bool acquired() const { return m_acquired; }
	private:
		EmergeManager *m_emerge;
		v3s16 m_minp;
		v3s16 m_maxp;
		bool m_acquired = false;
	};

	u32 m_qlimit_total;
	u32 m_qlimit_diskonly;
	u32 m_qlimit_generate;

	// Emerge metrics
	MetricCounterPtr m_completed_emerge_counter[5];

	// Managers of various map generation-related components
	// Note that each Mapgen gets a copy(!) of these to work with
	BiomeGen *biomegen;
	BiomeManager *biomemgr;
	OreManager *oremgr;
	DecorationManager *decomgr;
	SchematicManager *schemmgr;

	// Requires m_queue_mutex held
	EmergeThread *getOptimalThread();

	bool pushBlockEmergeData(
		v3s16 pos,
		u16 peer_requested,
		u16 flags,
		EmergeCompletionCallback callback,
		void *callback_param,
		bool *entry_already_exists);

	bool popBlockEmergeData(v3s16 pos, BlockEmergeData *bedata);

	void reportCompletedEmerge(EmergeAction action);

	friend class EmergeThread;
};
