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
//    before it. Across a border they read the neighbour's candidates in the border
//    strip, which the chunk works out itself from the same keyed draws
//    (docs/technical/world-coordinates.md 8).
//
// 4. KEYED DRAWS: every number a candidate draws is a hash of the chunk's seed, its
//    def's name, its own number, and which draw it is (assets::draws), so a vetoed
//    candidate moves no other candidate's draws, and the draws are the same with every
//    compiler and standard library. The draw scheme is part of the world.
//
// 5. ENTITY REMOVAL: Supports removing entities when harvested/destroyed.
//    Called by ActionSystem when collection actions complete. A removal is
//    kept for the session, by the entity's candidate number in its chunk: a
//    chunk that unloads and is placed again comes back without what was
//    removed from it, and with its resource pools as harvesting left them.
//
// 6. REGROWTH: A non-destructive harvest (a berry bush) stamps the time the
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
#include "RemovalCursor.h"
#include "SpatialIndex.h"
#include "SubChunkGrid.h"

#include "assets/AssetDefinition.h"

#include <world/Biome.h>
#include <world/ChangeLog.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <array>
#include <cassert>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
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
	class PlantFields;

	/// The numbers placement draws: explicit 64-bit hashes and explicit maps from their bits to a range, so the same key
	/// gives the same number with every compiler and standard library (no std:: engine or distribution decides the
	/// world).
	namespace draws {

		/// SplitMix64's finalizer.
		[[nodiscard]] uint64_t mix(uint64_t value);

		/// An order-sensitive hash of `hash` and `value`.
		[[nodiscard]] uint64_t combine(uint64_t hash, uint64_t value);

		/// A def's place in the keys: a hash of its name's bytes, so it is the same whatever order defs load in.
		[[nodiscard]] uint64_t nameKey(std::string_view name);

		/// All 64 bits of a hash of the chunk's name and the world seed.
		[[nodiscard]] uint64_t chunkSeed(world::ChunkCoordinate chunk, uint64_t worldSeed);

		/// The key of one candidate: its chunk's seed, its def, and its number in the chunk.
		[[nodiscard]] uint64_t candidateKey(uint64_t chunkSeed, uint64_t defKey, uint32_t candidate);

		/// The top 24 bits as a float in [0, 1), every value exact.
		[[nodiscard]] float unit(uint64_t bits);

		/// A float from `low` up to `high`.
		[[nodiscard]] float between(uint64_t bits, float low, float high);

		/// A whole number from `low` to `high`, both included (`low` when `high` is below it).
		[[nodiscard]] uint32_t wholeBetween(uint64_t bits, uint32_t low, uint32_t high);

	} // namespace draws

	/// Chunk data needed for entity placement
	struct ChunkPlacementContext {
		world::ChunkCoordinate coord;
		uint64_t			   worldSeed = 0;
		/// The grid the chunk is laid on: its neighbours, the grove and tree-age noise, and the cell a tree's traits come
		/// from are this grid's.
		world::WorldGrid grid;

		/// Get biome at local tile coordinates
		/// @param localX Tile X within chunk (0 to kChunkSize-1)
		/// @param localY Tile Y within chunk (0 to kChunkSize-1)
		/// @return Primary biome at this tile
		std::function<world::Biome(uint16_t localX, uint16_t localY)> getBiome;

		/// The biome at local tile (localX, localY) of `neighbor`, one of the chunks beside this one, as that chunk picks
		/// it for itself: relationships read the neighbour's candidates near the border, and those must be the ones the
		/// neighbour places.
		std::function<world::Biome(world::ChunkCoordinate neighbor, uint16_t localX, uint16_t localY)> neighborBiome;

		/// Whether a spot, in metres from the chunk's north-west corner, is in water, from the chunk's terrain polygons
		/// (terrain-polygons-architecture.md D1), which are in the chunk's frame.
		std::function<bool(glm::dvec2 metersFromCorner)> isWater;

		/// The land surface painted at a spot in the chunk square, in metres from its north-west corner:
		/// the ground shader's field (SurfaceField, D16), so what grows on a spot is
		/// what is drawn there. Never Water; isWater answers that.
		std::function<world::Surface(glm::dvec2 metersFromCorner)> landSurface;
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
		world::WorldGrid		  grid; ///< The grid the chunk was placed on
		std::vector<PlacedEntity> entities;
		SpatialIndex			  spatialIndex{};
		size_t					  entitiesPlaced = 0;
		uint64_t				  drawnMarksVersion = 0; ///< The executor's drawn marks it was drawn with
		/// The entities it drew marked, by offset in the chunk and def: with the marks as they are now, what storing it
		/// must redraw when they changed while it rolled.
		std::vector<std::pair<ChunkOffset, std::string>> markedEntities;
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
		/// resource pool is rolled once in a session, from its own candidate's key: one that has a
		/// pool already keeps it.
		/// @param result The async result from computeChunkEntities()
		/// @note NOT thread-safe - call only from main thread
		void storeChunkResult(AsyncChunkPlacementResult&& result);

		/// Get the spatial index of a chunk whose placement was stored.
		/// Returns nullptr if none is stored.
		[[nodiscard]] const SpatialIndex* getChunkIndex(world::ChunkCoordinate coord) const;

		/// What placement keeps for one chunk, in bytes (world/chunk/ChunkMemory.h's rules): its index while it is stored,
		/// and its records, which outlive its unloading: what was removed from it, what is drawn marked, its edit counts,
		/// and its entities' regrowth times and resource pools.
		struct PlacedChunkMemory {
			SpatialIndex::Memory index;
			size_t				 records = 0;

			[[nodiscard]] size_t total() const { return index.total() + records; }
		};
		[[nodiscard]] PlacedChunkMemory placedChunkMemory(world::ChunkCoordinate chunk) const;

		/// Every chunk placement keeps a record for, loaded or not, in no particular order.
		[[nodiscard]] std::vector<world::ChunkCoordinate> recordedChunks() const;

		/// The sheet the stored chunks were placed on, which a reader of getChunkIndex() takes a point into a chunk's
		/// frame with (metersFromCorner) and reads a placed entity's point with. Only while a chunk is stored.
		[[nodiscard]] const world::WorldGrid& placedGrid() const;

		/// Moves whenever a chunk's index is stored, dropped, has an entity taken out, or has one drawn with or without a
		/// mark, so what is kept against the placed entities knows when to look again.
		[[nodiscard]] uint64_t indexRevision() const { return m_indexRevision; }

		/// A placed entity a point query found, and the chunk whose index holds it.
		struct PlacedHit {
			world::ChunkCoordinate chunk;
			const PlacedEntity*	   entity = nullptr;
			world::WorldPoint	   point; // where it stands: entity->point on the grid the chunk was placed on
		};

		/// The placed entities within `radius` metres of `center`, edge included, from every placed chunk the
		/// circle reaches: chunk by chunk from WorldGrid::chunksNear on the grid the chunks were placed on, each
		/// chunk's in its index's order. Valid until an index changes.
		[[nodiscard]] std::vector<PlacedHit> placedNear(world::WorldPoint center, float radius) const;

		/// The placed entities in the box with low corner `low` and `size` metres east and south, edges included,
		/// chunk by chunk from WorldGrid::chunksCovering on the grid the chunks were placed on, each chunk's in its
		/// index's order.
		[[nodiscard]] std::vector<PlacedHit> placedIn(world::WorldPoint low, glm::vec2 size) const;

		/// Those of one chunk alone; none when it isn't placed.
		[[nodiscard]] std::vector<PlacedHit> placedIn(world::ChunkCoordinate chunk, world::WorldPoint low, glm::vec2 size) const;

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

		/// One entity removeEntity took out of a chunk index, by the identity removeEntity takes, and the index's
		/// membershipVersion before and after, so a reader that kept the index's version can tell this removal alone moved it.
		struct RemovedEntity {
			world::ChunkCoordinate coord;
			world::WorldPoint	   point; // as the index stored it, the point every reader of the index was given
			std::string			   defName;
			uint64_t			   indexBefore = 0;
			uint64_t			   indexAfter = 0;
		};

		/// Start reading the removals from now on (a destructive harvest felling a tree, a depleted resource node, a
		/// site or the landing cleared). The nav mesh holds a ring per blocking entity and takes out just the removed
		/// ones, and the mark system drops the marks on them; chunk membership alone doesn't show an in-chunk removal.
		[[nodiscard]] RemovalCursor followRemovals();

		/// Visit each removal since `cursor` last read, oldest first, and move it on. Nothing a reader follows is
		/// dropped before it reads it.
		/// `visit` must not remove an entity: the log is read in place.
		template <typename Visit>
		void readRemovals(const RemovalCursor& cursor, Visit&& visit) {
			assert(cursor && "a cursor followRemovals gave");
			readingRemovals = true;
			[[maybe_unused]] const bool reached = m_removals.forEachChangeSince(*cursor.read, visit);
			readingRemovals = false;
			assert(reached && "a followed cursor's removals are kept until it reads them");
			*cursor.read = m_removals.version();
			forgetReadRemovals();
		}

		/// How many removals the executor holds for readers yet to read them.
		[[nodiscard]] std::size_t removalsHeld() const { return m_removals.held(); }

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
		void addPlacedIn(world::ChunkCoordinate chunk, world::WorldPoint low, glm::vec2 size, std::vector<PlacedHit>& hits) const;

		const AssetRegistry&	 m_registry;
		DependencyGraph			 m_dependencyGraph;
		std::vector<std::string> m_spawnOrder; // Topologically sorted entity types
		bool					 m_initialized = false;

		// Per-chunk spatial indices
		std::unordered_map<world::ChunkCoordinate, SpatialIndex> m_chunkIndices;
		uint64_t												 m_indexRevision = 0;

		// The sheet the stored chunks were placed on (AsyncChunkPlacementResult::grid), whose chunks point queries
		// walk; none before a chunk is stored.
		std::optional<world::WorldGrid> m_grid;

		world::ChangeLog<RemovedEntity, world::kChangeLogUnbounded> m_removals;
		std::vector<std::weak_ptr<uint64_t>>						m_removalReaders;
		bool														readingRemovals = false;
		void														forgetReadRemovals();

		std::unordered_map<world::ChunkCoordinate, StaticEdits> m_staticEdits;

		/// One entity's identity for its cooldown and resource pool: its point's 0.1 m cell, the cell colonist
		/// Memory's place key cuts, named by the point's chunk and WorldGrid::cellInChunk, and its interned def id.
		/// Two bushes of one def in the same tile are two entities and never share a regrowth timer or a pool.
		struct EntityStateKey {
			world::ChunkCoordinate chunk;
			uint32_t			   cellInChunk = 0;
			uint32_t			   defNameId = 0;

			bool operator==(const EntityStateKey& other) const = default;
		};

		struct EntityStateKeyHash {
			std::size_t operator()(const EntityStateKey& key) const {
				return static_cast<std::size_t>(
					draws::combine(draws::combine(std::hash<world::ChunkCoordinate>{}(key.chunk), key.cellInChunk), key.defNameId)
				);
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

		/// A removed entity by its candidate number in its chunk and its def. A candidate's draws are its own, so the
		/// entity comes back as the same candidate whatever else in the chunk was removed, and a neighbour of the same
		/// def a few centimetres away is never taken for it.
		struct RemovedEntityKey {
			uint32_t candidate = 0;
			uint32_t defNameId = 0;

			bool operator==(const RemovedEntityKey& other) const = default;
		};

		struct RemovedEntityKeyHash {
			std::size_t operator()(const RemovedEntityKey& key) const {
				return static_cast<std::size_t>(draws::combine(key.candidate, key.defNameId));
			}
		};

		using RemovedEntityKeys = std::unordered_set<RemovedEntityKey, RemovedEntityKeyHash>;

		/// The entities removeEntity has taken out of each chunk this session, one key for each.
		/// Unloading the chunk keeps them; only clear() drops them. Placement workers read it
		/// while the main thread adds to it, so every access holds the mutex.
		std::unordered_map<world::ChunkCoordinate, RemovedEntityKeys> removedEntities;
		mutable std::mutex											  removedEntitiesMutex;

		/// A marked entity by where the chunk's roll stood it in the chunk, exactly, and its def. A chunk rolls the same
		/// every time, so the entity comes back at the same offset to the micrometre, and is drawn marked only at exactly
		/// that offset (SpatialIndex::at). Keyed by place rather than by candidate, since a mark can be set while its chunk
		/// isn't stored, when only the point is known.
		struct MarkedEntityKey {
			ChunkOffset offset;
			uint32_t	defNameId = 0;

			bool operator==(const MarkedEntityKey& other) const = default;
		};

		struct MarkedEntityKeyHash {
			std::size_t operator()(const MarkedEntityKey& key) const {
				return static_cast<std::size_t>(
					draws::combine(draws::combine(key.offset.xMicrometers(), key.offset.yMicrometers()), key.defNameId)
				);
			}
		};

		using DrawnMarks = std::unordered_map<MarkedEntityKey, std::string, MarkedEntityKeyHash>;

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

		/// Draw the entity of `defName` at `offset` in the stored index of `chunk` with its def's template for `kind`;
		/// a short static whose template changes moves its sub-region's baked count.
		void drawWithMark(world::ChunkCoordinate chunk, ChunkOffset offset, const std::string& defName, std::string_view kind);

		/// The key `setMark` and `drawnMark` file the thing of `defName` at `point` under: the stored entity's own offset
		/// when its chunk is stored and holds it within a millimetre, else the point's own offset.
		[[nodiscard]] MarkedEntityKey markedEntityKey(world::WorldPoint point, const std::string& defName) const;

		/// Build dependency graph from asset definitions
		void buildDependencyGraph();

		/// Crown radius in meters by template id, for the templates of crown-spaced defs placed in
		/// one chunk (PlacementParams::crownSpacing); 0 for any other template. `largest` is the
		/// biggest radius held.
		struct CrownRadii {
			std::unordered_map<uint32_t, float> byTemplate;
			float								largest = 0.0F;
		};

		/// One of a def's relationships with its target resolved to the defs it names.
		struct ResolvedRelationship {
			RelationshipKind				kind = RelationshipKind::Affinity;
			std::unordered_set<std::string> targets;
			float							distance = 0.0F;
			float							factor = 1.0F; // strength for an affinity, penalty for an avoidance
		};

		[[nodiscard]] std::vector<ResolvedRelationship> resolveRelationships(const AssetDefinition& def) const;

		// The largest a def's relationships can scale its spawn chance: the product of its affinities above 1.
		[[nodiscard]] static float mostBoost(const std::vector<ResolvedRelationship>& relationships);

		/// One neighbour's candidates near the chunk, each stored in the neighbour's own frame.
		struct BorderStrip {
			world::ChunkCoordinate neighbor;
			world::MeterBox		   ground; // the neighbour's, in the placed chunk's axes
			SpatialIndex		   candidates;
		};

		/// The neighbours' candidates near the chunk, for every def a relationship names, each within the farthest
		/// distance a relationship naming it reaches: worked out from the neighbours' keyed draws in each neighbour's
		/// own biome, on its own ground, rolled at the def's spawn chance times its mostBoost, and before any other
		/// veto (water, spacing, relationships). Every candidate a neighbour places is among them. The neighbours are
		/// the context grid's, however many it has, so no other grid enters a relationship.
		[[nodiscard]] std::vector<BorderStrip> borderCandidates(const ChunkPlacementContext& context, const PlantFields& fields) const;

		/// Place all entities of a given type in a chunk. Relationships are tested against `chunkIndex`, what the
		/// chunk has placed so far, and `border`, the neighbours' candidates.
		void placeEntityType(
			const std::string&				defName,
			const ChunkPlacementContext&	context,
			const PlantFields&				fields,
			SpatialIndex&					chunkIndex,
			const std::vector<BorderStrip>& border,
			CrownRadii&						crowns,
			std::vector<PlacedEntity>&		outEntities
		) const;
	};

} // namespace assets
