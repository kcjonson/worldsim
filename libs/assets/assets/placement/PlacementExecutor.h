#pragma once

// Placement Executor - Entity Placement Engine
//
// This is the central orchestrator for procedural entity placement in chunks.
// It transforms asset definitions (trees, bushes, stones, etc.) into actual
// placed entities in the world, respecting biome rules, spawn probabilities,
// and inter-entity relationships.
//
// Key Responsibilities:
// 1. DEPENDENCY-ORDERED SPAWNING: Entities are spawned in dependency order
//    (e.g., trees before mushrooms that "require nearby Tree"). Built from
//    asset definitions using DependencyGraph for topological sorting.
//
// 2. RELATIONSHIP-BASED PROBABILITY: Spawn probability is modified by
//    relationships defined in asset XML (e.g., "near Tree" → 2x probability,
//    "requires nearby Water" → must have water tile within radius).
//
// 3. ONE CHUNK AT A TIME: a chunk's relationships read only its own index, never a
//    neighbour's, so what a chunk holds does not depend on which chunks were placed
//    before it (docs/technical/world-coordinates.md 8).
//
// 4. ENTITY REMOVAL: Supports removing entities when harvested/destroyed.
//    Called by ActionSystem when collection actions complete. A removal is
//    kept for the session: a chunk that unloads and is placed again comes
//    back without what was removed from it, and with its resource pools as
//    harvesting left them.
//
// 5. REGROWTH: A non-destructive harvest (a berry bush) stamps the time the
//    entity is ready again. Times are the caller's simulation clock; assets
//    keeps none of its own. An entry lapses on the first lookup past its time.
//
// Thread Safety:
// - processChunk() modifies internal state - NOT thread-safe
// - computeChunkEntities() is const and thread-safe for parallel chunk gen
// - storeChunkResult() must be called from main thread after async compute
//
// Usage Flow:
// 1. Create PlacementExecutor with AssetRegistry reference
// 2. Call initialize() after assets are loaded (builds dependency graph)
// 3. For each chunk: processChunk() or computeChunkEntities()+storeChunkResult()
// 4. Query getChunkIndex() for spatial lookups
//
// Related Documentation:
// - /docs/design/game-systems/world/entity-placement.md (design spec)
// - /docs/technical/procedural-generation.md (algorithm details)
// - AssetDefinition.h for PlacementRelationship struct

#include "DependencyGraph.h"
#include "PlacementTypes.h"
#include "SpatialIndex.h"
#include "SubChunkGrid.h"

#include "assets/AssetDefinition.h"

#include <world/Biome.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace world {
	enum class Surface : uint8_t;
}

namespace assets {

	class AssetRegistry;

	/// Chunk data needed for entity placement
	struct ChunkPlacementContext {
		world::ChunkCoordinate coord;
		uint64_t			   worldSeed = 0;
		/// The sheet the chunk is laid on: where it wraps, the grove and tree-age noise read through
		/// its lattices and a tree's traits come from its wrapped decimetre cell.
		world::WorldGrid grid = world::WorldGrid::landingLaid();

		/// Get biome at local tile coordinates
		/// @param localX Tile X within chunk (0 to kChunkSize-1)
		/// @param localY Tile Y within chunk (0 to kChunkSize-1)
		/// @return Primary biome at this tile
		std::function<world::Biome(uint16_t localX, uint16_t localY)> getBiome;

		/// Whether a point is in water, from the chunk's terrain polygons
		/// (terrain-polygons-architecture.md D1).
		std::function<bool(world::WorldPoint point)> isWater;

		/// The land surface painted at a world position (meters) in the chunk square:
		/// the ground shader's field (SurfaceField, D16), so what grows on a spot is
		/// what is drawn there. Never Water; isWater answers that.
		std::function<world::Surface(glm::vec2 worldPos)> landSurface;
	};

	/// Result of placing entities in a chunk
	struct ChunkPlacementResult {
		world::ChunkCoordinate	  coord;
		std::vector<PlacedEntity> entities;
		size_t					  entitiesPlaced = 0;
	};

	/// Result of async chunk computation (includes spatial index for later storage)
	struct AsyncChunkPlacementResult {
		world::ChunkCoordinate	  coord;
		uint64_t				  worldSeed = 0;	///< World seed for deterministic resource count init
		std::vector<PlacedEntity> entities;
		SpatialIndex			  spatialIndex;
		size_t					  entitiesPlaced = 0;
		uint64_t				  drawnMarksVersion = 0; ///< The executor's drawn marks it was drawn with
		/// The entities it drew marked, by point and def: with the marks as they are now, what storing it must redraw
		/// when they changed while it rolled.
		std::vector<std::pair<world::WorldPoint, std::string>> markedEntities;
	};

	/// Placement Executor - Main entity placement engine.
	/// Processes chunks and spawns entities based on biome rules and relationships.
	class PlacementExecutor {
	  public:
		/// Create executor with reference to asset registry
		explicit PlacementExecutor(const AssetRegistry& registry);

		/// Initialize the executor by building dependency graph from asset definitions.
		/// Call this after all assets are loaded.
		void initialize();

		/// Place entities in a chunk according to biome rules and relationships.
		/// @param context Chunk data (coord, seed, biome/ground lookups)
		/// @return Placement result with list of spawned entities
		/// @note This method modifies internal state - NOT thread-safe
		ChunkPlacementResult processChunk(const ChunkPlacementContext& context);

		/// Compute entity placements without storing to internal state (thread-safe).
		/// Use this for async/background processing, then call storeChunkResult() on main thread.
		/// The chunk is rolled whole, the same every time, and the entities removeEntity has taken
		/// out of it this session are then left out of the result.
		/// @param context Chunk data (coord, seed, biome/ground lookups)
		/// @return Result including computed SpatialIndex for later storage
		/// @note Thread-safe: does not modify internal state
		[[nodiscard]] AsyncChunkPlacementResult
		computeChunkEntities(const ChunkPlacementContext& context) const;

		/// Store a pre-computed chunk result (main thread only).
		/// Call this after computeChunkEntities() completes on a background thread. An entity's
		/// resource pool is rolled once in a session: one that has a pool already keeps it.
		/// @param result The async result from computeChunkEntities()
		/// @note NOT thread-safe - call only from main thread
		void storeChunkResult(AsyncChunkPlacementResult&& result);

		/// Get the spatial index for a previously processed chunk.
		/// Returns nullptr if chunk hasn't been processed.
		[[nodiscard]] const SpatialIndex* getChunkIndex(world::ChunkCoordinate coord) const;

		/// Moves whenever a chunk's index is stored, dropped, has an entity taken out, or has one drawn with or without a
		/// mark, so what is kept against the placed entities knows when to look again.
		[[nodiscard]] uint64_t indexRevision() const { return m_indexRevision; }

		/// A placed entity a point query found, and the chunk whose index holds it.
		struct PlacedHit {
			world::ChunkCoordinate chunk;
			const PlacedEntity*	   entity = nullptr;
		};

		/// The placed entities within `radius` metres of `center`, edge included, from every placed chunk the
		/// circle reaches: chunk by chunk from WorldGrid::chunksNear, each chunk's in its index's order. Valid
		/// until an index changes.
		[[nodiscard]] std::vector<PlacedHit> placedNear(world::WorldPoint center, float radius) const;

		/// The placed entities in the box with low corner `low` and `size` metres east and north, edges included,
		/// chunk by chunk from WorldGrid::chunksCovering, each chunk's in its index's order.
		[[nodiscard]] std::vector<PlacedHit> placedIn(world::WorldPoint low, glm::vec2 size) const;

		/// Drop the chunk's index (call when chunk is unloaded). What was removed from the chunk,
		/// and its entities' cooldowns and resource pools, are kept for when it is placed again.
		void unloadChunk(world::ChunkCoordinate coord);

		/// Remove an entity at the specified position, with its cooldown and resource pool, for
		/// the rest of the session: placing its chunk again leaves it out.
		/// @param coord Chunk coordinate containing the entity
		/// @param point Where the entity stands
		/// @param defName DefName of the entity to remove
		/// @return true if entity was found and removed
		bool removeEntity(world::ChunkCoordinate coord, world::WorldPoint point, const std::string& defName);

		/// Erase an entity's cooldown and resource pool. removeEntity does this for placed flora; a
		/// runtime-spawned harvestable (an ECS entity in no chunk index) is forgotten here when taken.
		void forgetEntityState(world::WorldPoint point, const std::string& defName);

		/// Start an entity regrowing after a non-destructive harvest: it is ready again at now + seconds,
		/// on the caller's clock. Every entry is kept across chunk unloads (it is keyed by the entity's point,
		/// not by chunk), so a bush regrowing when its chunk unloads is still regrowing on reload until
		/// its time. Lapsed entries nothing looked up again are swept here once the map has doubled since
		/// the last sweep, so it stays within twice the entities regrowing at that sweep.
		void startRegrowth(world::WorldPoint point, uint32_t defNameId, double now, double seconds);

		/// When a regrowing entity is ready again, or nullopt if it is ready at `now`. An entry whose time
		/// has come is erased here. Keyed by interned def id (AssetRegistry::getDefNameId), so a lookup
		/// hashes three integers and never a name.
		[[nodiscard]] std::optional<double> regrowthReadyAt(world::WorldPoint point, uint32_t defNameId, double now);

		/// Regrowth entries held, lapsed ones not yet looked up or swept included
		[[nodiscard]] size_t regrowthEntryCount() const { return m_regrowthReadyAt.size(); }

		/// Initialize resource count for an entity (called during spawn)
		/// @param point Where the entity stands
		/// @param defName DefName of the entity
		/// @param count Initial resource count
		void initResourceCount(world::WorldPoint point, const std::string& defName, uint32_t count);

		/// Get the current resource count for an entity
		/// @return Resource count, or nullopt if entity has no resource tracking or its pool is empty
		[[nodiscard]] std::optional<uint32_t> getResourceCount(world::WorldPoint point, const std::string& defName) const;

		/// Withdraw up to `requested` units from an entity's resource pool after a harvest.
		/// @return The number of units actually removed (clamped to what the pool held; 0 if
		///         the entity has no resource tracking). Once this empties the pool, a following
		///         getResourceCount() returns nullopt (= depleted), on later loads of its chunk too.
		uint32_t decrementResourceCount(world::WorldPoint point, const std::string& defName, uint32_t requested);

		/// One entity removeEntity took out of a chunk index, by the identity removeEntity takes.
		struct RemovedEntity {
			world::ChunkCoordinate coord;
			world::WorldPoint	   point;
			std::string			   defName;
		};

		/// The entities removed since the last call (a destructive harvest felling a tree, a
		/// depleted resource node), oldest first, and forgets them. The nav mesh holds a ring per
		/// blocking entity and takes out just the removed ones; chunk membership alone doesn't
		/// show an in-chunk removal. Its one reader takes them every tick, which bounds the list.
		[[nodiscard]] std::vector<RemovedEntity> takeRemovals() { return std::exchange(m_removals, {}); }

		using SubRegionCounts = std::array<uint32_t, kSubChunkCount>;

		/// How many times a short static in each sub-region of a chunk has changed since its index was stored, by
		/// sub-region index (subChunkIndexOf) and by what draws them: `baked` for the short flora in the chunk's baked
		/// mesh, which moves when removeEntity takes one out or setMark changes the template one draws, and `groundcover`
		/// for the instanced tufts, which moves when one is taken out. Each of those renderers builds a chunk once and
		/// keeps the counts it built at; where a count has moved since, what it holds for that sub-region is stale.
		/// Tall occluders are drawn live from the index and counted nowhere: felling or marking a tree rebuilds nothing.
		struct StaticEdits {
			SubRegionCounts baked{};
			SubRegionCounts groundcover{};
		};

		/// The chunk's counts; null while no short static in it has changed.
		[[nodiscard]] const StaticEdits* staticEdits(world::ChunkCoordinate coord) const;

		/// Draw the thing of `defName` at `point` with its def's template for a mark of `kind` (a mark kind's id, as
		/// assets/config/orders/marks.xml names it), or its unmarked one for an empty kind. A def that doesn't draw that
		/// kind itself (AssetDefinition::drawsMark) draws unmarked. Kept for the session, as a removal is: a chunk placed
		/// again draws its marked things marked. A tall thing swaps its template in the index, which the depth gather
		/// reads live; a short one also moves its sub-region's `baked` count, so many marked in one frame are one rebake
		/// of each sub-region they touch.
		void setMark(world::WorldPoint point, const std::string& defName, std::string_view kind);

		/// The kind of mark the thing of `defName` at `point` is drawn with; empty when it is drawn unmarked.
		[[nodiscard]] std::string drawnMark(world::WorldPoint point, const std::string& defName) const;

		/// Get spawn order (for debugging/testing)
		[[nodiscard]] const std::vector<std::string>& getSpawnOrder() const { return m_spawnOrder; }

		/// Check if executor has been initialized
		[[nodiscard]] bool isInitialized() const { return m_initialized; }

		/// Clear all state
		void clear();

	  private:
		const AssetRegistry&	 m_registry;
		DependencyGraph			 m_dependencyGraph;
		std::vector<std::string> m_spawnOrder; // Topologically sorted entity types
		bool					 m_initialized = false;

		// Per-chunk spatial indices
		std::unordered_map<world::ChunkCoordinate, SpatialIndex> m_chunkIndices;
		uint64_t												 m_indexRevision = 0;

		std::vector<RemovedEntity> m_removals;

		std::unordered_map<world::ChunkCoordinate, StaticEdits> m_staticEdits;

		static constexpr world::CellSize kEntityStateCellSize = *world::CellSize::fromMillimeters(100);

		/// One entity's identity for its cooldown and resource pool: its point's 0.1 m cell, the cell colonist
		/// Memory's place key cuts, and its interned def id. Two bushes of one def in the same tile are two
		/// entities and never share a regrowth timer or a pool.
		struct EntityStateKey {
			world::WorldCell cell;
			uint32_t		 defNameId = 0;

			bool operator==(const EntityStateKey& other) const = default;
		};

		struct EntityStateKeyHash {
			std::size_t operator()(const EntityStateKey& key) const {
				return std::hash<world::WorldCell>{}(key.cell) * 31 + std::hash<uint32_t>{}(key.defNameId);
			}
		};

		/// The time each regrowing entity is ready again, on the caller's clock
		std::unordered_map<EntityStateKey, double, EntityStateKeyHash> m_regrowthReadyAt;

		/// startRegrowth sweeps lapsed entries once the map reaches this size
		static constexpr size_t kMinRegrowthSweepSize = 1024;
		size_t					m_regrowthSweepSize = kMinRegrowthSweepSize;

		/// Remaining resource pool (units left to harvest), per entity. An emptied pool stays here at
		/// zero, which tells it from one never rolled, so placing its chunk again does not refill it.
		std::unordered_map<EntityStateKey, uint32_t, EntityStateKeyHash> m_resourceCounts;

		/// A removed or marked entity by what the chunk's roll gave it: its point, exactly, and its def. A
		/// chunk rolls the same every time, so the entity comes back at the same point to the nanometre,
		/// and a neighbour of the same def a few centimetres away is never taken for it. That holds
		/// because no roll reads another chunk.
		struct RolledEntityKey {
			world::WorldPoint point;
			uint32_t		  defNameId = 0;

			bool operator==(const RolledEntityKey& other) const = default;
		};

		struct RolledEntityKeyHash {
			std::size_t operator()(const RolledEntityKey& key) const {
				return std::hash<world::WorldPoint>{}(key.point) * 31 + std::hash<uint32_t>{}(key.defNameId);
			}
		};

		using RemovedEntityKeys = std::unordered_set<RolledEntityKey, RolledEntityKeyHash>;

		/// The entities removeEntity has taken out of each chunk this session, one key for each.
		/// Unloading the chunk keeps them; only clear() drops them. Placement workers read it
		/// while the main thread adds to it, so every access holds the mutex.
		std::unordered_map<world::ChunkCoordinate, RemovedEntityKeys> removedEntities;
		mutable std::mutex											  removedEntitiesMutex;

		using DrawnMarks = std::unordered_map<RolledEntityKey, std::string, RolledEntityKeyHash>;

		/// The kind each marked thing of a chunk is drawn with (setMark), kept for the session. Placement workers read it
		/// while the main thread changes it, so every access holds the mutex, as does drawnMarksVersion, which moves with
		/// every change.
		std::unordered_map<world::ChunkCoordinate, DrawnMarks> drawnMarks;
		uint64_t											   drawnMarksVersion = 0;
		mutable std::mutex									   drawnMarksMutex;

		[[nodiscard]] EntityStateKey makeEntityStateKey(world::WorldPoint point, const std::string& defName) const;
		[[nodiscard]] static EntityStateKey makeEntityStateKey(world::WorldPoint point, uint32_t defNameId);

		/// Take the chunk's removed entities out of a freshly rolled result, entity list and index both
		void dropRemovedEntities(AsyncChunkPlacementResult& result) const;

		/// Draw the chunk's marked things in a freshly rolled result with their marked templates, entity list and index
		/// both, and note the drawn marks' version it was drawn at.
		void drawMarkedEntities(AsyncChunkPlacementResult& result) const;

		/// Draw the entity of `defName` at `point` in the stored index of chunk `filed` with its def's template for `kind`;
		/// a short static whose template changes moves its sub-region's baked count.
		void drawWithMark(world::ChunkCoordinate filed, world::WorldPoint point, const std::string& defName, std::string_view kind);

		/// Build dependency graph from asset definitions
		void buildDependencyGraph();

		/// Crown radius in meters by template id, for the templates of crown-spaced defs placed in
		/// one chunk (PlacementParams::crownSpacing); 0 for any other template. `largest` is the
		/// biggest radius held.
		struct CrownRadii {
			std::unordered_map<uint32_t, float> byTemplate;
			float								largest = 0.0F;
		};

		/// Place all entities of a given type in a chunk
		void placeEntityType(
			const std::string&			  defName,
			const ChunkPlacementContext&  context,
			SpatialIndex&				  chunkIndex,
			std::mt19937&				  rng,
			CrownRadii&					  crowns,
			std::vector<PlacedEntity>&	  outEntities
		) const;

		/// Calculate spawn probability modifier from relationships
		/// @param def Asset definition with relationships
		/// @param point The place being tested
		/// @param chunkIndex Current chunk's spatial index
		/// @return Probability multiplier (1.0 = no change, 0 = don't spawn)
		float calculateRelationshipModifier(
			const AssetDefinition&		  def,
			world::WorldPoint			  point,
			const SpatialIndex&			  chunkIndex
		) const;

		/// Check if a "requires" relationship is satisfied
		bool isRequirementSatisfied(
			const PlacementRelationship&  rel,
			const std::string&			  defName,
			world::WorldPoint			  point,
			const SpatialIndex&			  chunkIndex
		) const;

		/// Get group members as a set for efficient lookup
		[[nodiscard]] std::unordered_set<std::string> getGroupMembersSet(const std::string& groupName) const;
	};

} // namespace assets
