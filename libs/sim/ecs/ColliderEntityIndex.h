#pragma once

// The ECS entities that are placed obstacles: every entity with a Location and an Appearance whose
// def has a blocking collider at its age class (a parts def's collider rings, rotatable-placed-items.md
// 11.1), movers (AgentRadius) and packaged things (Packaged) aside. Each is held as the
// assets::PlacedEntity the placement executor would hold for it (def, position, rotation, scale, age
// class), so nav, collision, and sight put each of its rings (nav::placedObstacleColliders) in the
// world through nav::placedObstacleOutline like any placed obstacle (rotatable-placed-items.md 11.2).
// The same walk lists every installed parts item, colliding or not, for PlacedItemIndex (placedParts),
// so the ECS is walked once for both.
//
// Derived data: refresh() reads the ECS and diffs it against what the index held, so it is never
// saved and a world whose entities were restored is indexed by its first refresh. Nothing creating,
// moving, or destroying an entity has to tell it. A refresh that finds nothing changed allocates nothing,
// and queryBox reads only the chunks its box touches, so far-off held things cost a query nothing.

#include "EntityID.h"

#include <assets/placement/SpatialIndex.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;
	struct Appearance;

	/// The ECS entity `entity` at `point` drawn as `appearance`, as the placement executor would hold it in the index of
	/// point.chunk(): def, place in that chunk to the micrometre, rotation, scale, and age class. The one projection of a
	/// spawned body, for the nav mesh and for whatever must agree with it about where that body is.
	[[nodiscard]] assets::PlacedEntity
	spawnedPlacement(const World& world, EntityID entity, world::WorldPoint point, const Appearance& appearance);

	class ColliderEntityIndex {
	  public:
		struct Entry {
			EntityID			 entity = kInvalidEntity;
			world::WorldPoint	 point; // where it stands: `placed` is held as point.chunk()'s index would hold it
			assets::PlacedEntity placed;
		};

		// What a refresh changed, each list in entity order. An entity that left, lost its collider, or
		// changed def, position, rotation, scale, or age class is a removal of the entry it had; one that
		// came, gained a collider, or changed is an addition of its new entry.
		struct Changes {
			std::vector<Entry> removed;
			std::vector<Entry> added;
		};

		// Brings the index to what `world` holds.
		[[nodiscard]] Changes refresh(World& world, const assets::AssetRegistry& registry);

		[[nodiscard]] const Entry* find(EntityID entity) const;
		// The entries whose point lies in the box with low corner `low` and `size` metres east and north, edges
		// included, in entity order, appended to `out`. Reads only the entries of the chunks the box touches.
		void					  queryBox(world::WorldPoint low, glm::vec2 size, std::vector<const Entry*>& out) const;
		[[nodiscard]] std::size_t size() const { return entries.size(); }
		/// Moves on every refresh that changed anything, so a reader deriving from the entries re-reads them only then.
		[[nodiscard]] std::uint64_t revision() const { return revisionCount; }
		/// Every entry, in entity order.
		[[nodiscard]] const std::map<EntityID, Entry>& all() const { return entries; }
		/// Every installed parts item the same walk finds, colliding or not (a flat one has no collider), in entity
		/// order: PlacedItemIndex's installed items, so the ECS is walked once for both.
		[[nodiscard]] const std::map<EntityID, Entry>& placedParts() const { return partsItems; }
		/// Moves whenever placedParts() changes.
		[[nodiscard]] std::uint64_t partsRevision() const { return partsRevisionCount; }

	  private:
		struct DefSeen {
			std::string	  defName;
			bool		  collides = false;
			bool		  parts = false;
			std::uint64_t pass = 0; // the refresh that last saw the entity
		};

		// Whether the entity's def has a collider at any age class, and whether it is a parts def, looked up in the
		// registry only when the entity is new or its def name changed, so the piles and props with neither cost a
		// compare a refresh. A registry hot reload does not refresh it: a def that gains a collider mid-game leaves its
		// existing entities non-blocking until they are re-created (a stale true is harmless, since refresh() re-checks
		// the def's colliders).
		[[nodiscard]] const DefSeen& defOf(EntityID entity, const std::string& defName, const assets::AssetRegistry& registry);

		// Holds in `items` the entry refresh() makes of the entity, replacing the one it held unless that is the same
		// obstacle; a replaced or new entry is reported in `removed` and `added` when given. True when `items` changed.
		static bool keepEntry(std::map<EntityID, Entry>& items, Entry&& made, std::vector<Entry>* removed, std::vector<Entry>* added);
		void		indexByChunk();

		std::map<EntityID, Entry>			  entries;
		std::map<EntityID, Entry>			  partsItems;
		// Each chunk's entries in entity order, pointing into `entries`: what queryBox reads. Rebuilt when they change.
		std::unordered_map<world::ChunkCoordinate, std::vector<const Entry*>> byChunk;
		// The registry's generation when the entries' colliders were last read from it: an entry the same since then
		// needs no second look.
		std::uint64_t registryGeneration = 0;
		std::uint64_t						  partsRevisionCount = 0;
		std::unordered_map<EntityID, DefSeen> defsSeen;
		std::uint64_t						  pass = 0;
		std::uint64_t						  revisionCount = 0;
	};

} // namespace ecs
