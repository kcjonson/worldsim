#pragma once

// Placement Executor - Entity Placement Engine
//
// Keeps what stands on the ground, chunk by chunk, and what has become of it since: removed, harvested, regrowing, marked.
//
// 1. ORDER: the kinds a chunk is placed with, in dependency order (e.g., trees before mushrooms that "require nearby Tree"),
//    from the asset definitions by a topological sort (DependencyGraph).
//
// 2. KEYED DRAWS: every number drawn for a thing is a hash of its key, which is its own on the whole planet, and which draw it
//    is (assets::draws), so the draws are the same with every compiler and standard library. The draw scheme is part of the
//    world.
//
// 3. ENTITY REMOVAL: Supports removing entities when harvested/destroyed.
//    Called by ActionSystem when collection actions complete. A removal is
//    kept for the session, by the entity's key: a
//    chunk that unloads and is placed again comes back without what was
//    removed from it, and with its resource pools as harvesting left them.
//
// 4. REGROWTH: A non-destructive harvest (a berry bush) stamps the time the
//    entity is ready again. Times are the caller's simulation clock; assets
//    keeps none of its own. An entry lapses on the first lookup past its time.
//
// Thread Safety:
// - computeChunkEntities() is const and thread-safe for parallel chunk gen
// - storeChunkResult() must be called from main thread after async compute
//
// Usage Flow:
// 1. Create PlacementExecutor with AssetRegistry reference
// 2. Call initialize() after assets are loaded (builds dependency graph)
// 3. For each chunk: computeChunkEntities()+storeChunkResult()
// 4. Query getChunkIndex() for spatial lookups
//
// Related Documentation:
// - /docs/technical/entity-placement-system.md
// - AssetDefinition.h for PlacementRelationship struct

#include "DependencyGraph.h"
#include "PlacementTypes.h"
#include "RemovalCursor.h"
#include "SpatialIndex.h"
#include "SubChunkGrid.h"

#include "assets/AssetDefinition.h"

#include <world/ChangeLog.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/SurfaceFieldParams.h>
#include <world/coordinates/WorldPoint.h>
#include <world/globe/GroundKeeper.h>
#include <world/planet/PlanetGround.h>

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

namespace assets {

	class AssetRegistry;

	namespace globe {
		class PlantPlacement;
	}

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

		/// The top 24 bits as a float in [0, 1), every value exact.
		[[nodiscard]] float unit(uint64_t bits);

		/// A float from `low` up to `high`.
		[[nodiscard]] float between(uint64_t bits, float low, float high);

		/// A whole number from `low` to `high`, both included (`low` when `high` is below it).
		[[nodiscard]] uint32_t wholeBetween(uint64_t bits, uint32_t low, uint32_t high);

	} // namespace draws

	/// What a chunk is placed by: the ground it was made with, shared so it outlives an unload.
	struct ChunkPlacementContext {
		world::ChunkCoordinate							coord;
		std::shared_ptr<const world::PlanetGround>		planet;
		std::shared_ptr<const world::globe::KeptGround> ground;
		world::SurfaceFieldParams						field;
		std::shared_ptr<const globe::PlantPlacement>	plants; // which plants and rocks stand on it
	};

	/// One entity's identity for its cooldown and resource pool: its point's 0.1 m cell, the cell colonist
	/// Memory's place key cuts, named by the point's chunk and WorldGrid::cellInChunk, and its interned def id.
	/// Two bushes of one def beside each other are two entities and never share a regrowth timer or a pool.
	struct EntityStateKey {
		world::ChunkCoordinate chunk;
		uint32_t			   cellInChunk = 0;
		uint32_t			   defNameId = 0;

		bool operator==(const EntityStateKey& other) const = default;
	};

	/// What an entity has to harvest before anybody has harvested from it.
	struct RolledPool {
		uint64_t	   entity = 0; // PlacedEntity::key
		EntityStateKey key;
		uint32_t	   count = 0;
	};

	/// Result of async chunk computation (includes spatial index for later storage)
	struct AsyncChunkPlacementResult {
		world::ChunkCoordinate	  coord;
		std::vector<PlacedEntity> entities;
		SpatialIndex			  spatialIndex{};
		std::vector<RolledPool>	  pools; ///< In the order of their keys
		uint64_t				  drawnMarksVersion = 0; ///< The executor's drawn marks it was drawn with
		/// The entities it drew marked, by offset in the chunk and def: with the marks as they are now, what storing it
		/// must redraw when they changed while it rolled.
		std::vector<std::pair<ChunkOffset, std::string>> markedEntities;

		/// Adds one, to the list and the index both.
		void add(const PlacedEntity& entity) {
			spatialIndex.insert(entity);
			entities.push_back(entity);
		}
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

		/// Compute entity placements without storing to internal state (thread-safe).
		/// Use this for async/background processing, then call storeChunkResult() on main thread.
		/// The chunk is placed whole, the same every time, and the entities removeEntity has taken
		/// out of it this session are then left out of the result.
		/// @param context Chunk data (coord, seed, ground)
		/// @return Result including computed SpatialIndex for later storage
		/// @note Thread-safe: does not modify internal state
		[[nodiscard]] AsyncChunkPlacementResult
		computeChunkEntities(const ChunkPlacementContext& context) const;

		/// Store a pre-computed chunk result (main thread only).
		/// Call this after computeChunkEntities() completes on a background thread. An entity's
		/// resource pool is rolled from its own key, the same each time: one that has been
		/// harvested from keeps what harvesting left it.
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

		/// Moves whenever a chunk's index is stored, dropped, has an entity taken out, or has one drawn with or without a
		/// mark, so what is kept against the placed entities knows when to look again.
		[[nodiscard]] uint64_t indexRevision() const { return m_indexRevision; }

		/// A placed entity a point query found, and the chunk whose index holds it.
		struct PlacedHit {
			world::ChunkCoordinate chunk;
			const PlacedEntity*	   entity = nullptr;
			world::WorldPoint	   point; // where it stands
		};

		/// The placed entities within `radius` metres of `center`, edge included, from every placed chunk the
		/// circle reaches, chunk by chunk, each chunk's in its index's order. Valid until an index changes. With `isWanted`,
		/// only those it holds for, and nothing is made for the rest: most of what is placed is grass.
		[[nodiscard]] std::vector<PlacedHit>
		placedNear(world::WorldPoint center, float radius, const std::function<bool(const PlacedEntity&)>& isWanted = {}) const;

		/// The placed entities in the box with low corner `low` and `size` metres east and south, edges included,
		/// chunk by chunk, each chunk's in its index's order.
		[[nodiscard]] std::vector<PlacedHit> placedIn(world::WorldPoint low, glm::vec2 size) const;

		/// Those of one chunk alone; none when it isn't placed.
		[[nodiscard]] std::vector<PlacedHit> placedIn(world::ChunkCoordinate chunk, world::WorldPoint low, glm::vec2 size) const;

		/// Drop the chunk's index (call when chunk is unloaded). What was removed from the chunk,
		/// and its entities' cooldowns and resource pools, are kept for when it is placed again.
		/// @return The index it had, empty if none: freeing a full one takes milliseconds, so the game does it on a worker
		SpatialIndex unloadChunk(world::ChunkCoordinate coord);

		/// Remove an entity at the specified position, with its cooldown and resource pool, for
		/// the rest of the session: placing its chunk again leaves it out.
		/// @param coord The chunk whose index holds the entity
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
			ChunkOffset			   storedOffset; // the same place exactly as the index held it: `point` may not convert back to it
			std::string			   defName;
			uint64_t			   indexBefore = 0;
			uint64_t			   indexAfter = 0;
		};

		/// Start reading the removals from now on (a destructive harvest felling a tree, a depleted resource node, a
		/// site or the landing cleared). The nav mesh holds a ring per blocking entity and takes out just the removed
		/// ones, the mark system drops the marks on them, the groundcover renderer its tufts, and a field's clearing keeps
		/// what it read of the tiles they stood far from; chunk membership alone doesn't show an in-chunk removal.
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

		/// How many times the short flora in each sub-region of a chunk's baked mesh has changed since its index was
		/// stored, by sub-region index (subChunkIndexOf): a count moves when removeEntity takes one out or setMark changes
		/// the template one draws. The renderer bakes a chunk once and keeps the counts it baked at; where one has moved
		/// since, what it holds for that sub-region is stale. Tall occluders are drawn live from the index, and groundcover
		/// follows the removals (followRemovals), so neither is counted.
		struct StaticEdits {
			SubRegionCounts baked{};
		};

		/// The chunk's counts; null while nothing in its baked mesh has changed.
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

		world::ChangeLog<RemovedEntity, world::kChangeLogUnbounded> m_removals;
		std::vector<std::weak_ptr<uint64_t>>						m_removalReaders;
		bool														readingRemovals = false;
		void														forgetReadRemovals();

		std::unordered_map<world::ChunkCoordinate, StaticEdits> m_staticEdits;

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

		/// The pools each stored chunk was rolled with, in the order of their keys. They go when it unloads, and are rolled
		/// the same when it is placed again.
		std::unordered_map<world::ChunkCoordinate, std::vector<RolledPool>> rolledPools;

		/// The units left to harvest in each entity harvested from, or spawned, this session, before what was rolled. An
		/// emptied pool stays here at zero, so placing its chunk again does not refill it.
		std::unordered_map<EntityStateKey, uint32_t, EntityStateKeyHash> changedPools;

		/// The units left in an entity's pool, zero in an emptied one, or nullopt with no pool.
		[[nodiscard]] std::optional<uint32_t> unitsIn(const EntityStateKey& key) const;

		using RemovedEntityKeys = std::unordered_set<uint64_t>; // by PlacedEntity::key

		/// The entities removeEntity has taken out of each chunk this session.
		/// Unloading the chunk keeps them; only clear() drops them. Placement workers read it
		/// while the main thread adds to it, so every access holds the mutex.
		std::unordered_map<world::ChunkCoordinate, RemovedEntityKeys> removedEntities;
		mutable std::mutex											  removedEntitiesMutex;

		/// A marked entity by where the chunk's roll stood it in the chunk, exactly, and its def. A chunk rolls the same
		/// every time, so the entity comes back at the same offset to the micrometre, and is drawn marked only at exactly
		/// that offset (SpatialIndex::at). Keyed by place rather than by its own key, since a mark can be set while its chunk
		/// isn't stored, when only the point is known.
		struct MarkedEntityKey {
			ChunkOffset offset;
			uint32_t	defNameId = 0;

			bool operator==(const MarkedEntityKey& other) const = default;
		};

		struct MarkedEntityKeyHash {
			std::size_t operator()(const MarkedEntityKey& key) const {
				return static_cast<std::size_t>(
					draws::combine(
						draws::combine(static_cast<uint32_t>(key.offset.xMicrometers()), static_cast<uint32_t>(key.offset.yMicrometers())), key.defNameId
					)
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

	};

} // namespace assets
