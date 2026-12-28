#pragma once

// Things standing on the ground as ECS entities rather than in the placement index: what player placement, a dev spawn,
// or a later sapling puts down (docs/technical/colony-orders.md, Spawned harvestables). World generation's things live in
// the placement index; these have a Location and an Appearance. One rule says which entities they are (isSpawnedThing),
// and one scan walks them (forEachSpawnedThing): the harvest's take, a site's keep-clear scan, the marks, and the order
// tools all read them through it.

#include "EntityID.h"
#include "PlaceKey.h"

#include <assets/placement/SpatialIndex.h>
#include <globe/SpaceGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;
	struct Appearance;

	/// Whether `entity` stands on the ground as a thing: it has a Location and an Appearance, and is no loose pile (those
	/// are LoosePileIndex's), mover, or crate (moved off a site as it is built, and never cut).
	[[nodiscard]] bool isSpawnedThing(const World& world, EntityID entity);

	/// Whether `entity` is a spawned thing whose def is harvestable.
	[[nodiscard]] bool isSpawnedHarvestable(const World& world, EntityID entity, const assets::AssetRegistry& registry);

	/// Visit every spawned thing with its point and appearance, in pool order, until `visit` returns false.
	void forEachSpawnedThing(
		const World& world, const std::function<bool(EntityID entity, world::WorldPoint point, const Appearance& appearance)>& visit
	);

	/// The spawned harvestables, read again from the world only when its membership could have changed (refresh says which
	/// components it watches). A write through getComponent is not seen; spawned things don't move.
	class SpawnedHarvestables {
	  public:
		struct Entry {
			EntityID			 entity = kInvalidEntity;
			uint32_t			 defNameId = 0;
			world::WorldPoint	 point; // where it stands: `placed` is held as point.chunk()'s index would hold it
			/// The thing as spawnedPlacement reads it (as the nav mesh does): no template is resolved, since sim draws nothing.
			assets::PlacedEntity placed;
			geometry::globe::SpaceBox box; // round the point
		};

		/// Brings the list to what `world` holds; a scan only when something it reads changed.
		void refresh(const World& world, const assets::AssetRegistry& registry);

		[[nodiscard]] const std::vector<Entry>& all() const { return entries; }

		/// Moves on every scan, so a reader deriving from the entries reads them again only then.
		[[nodiscard]] uint64_t version() const { return scans; }

		/// The entry at the place `target` names; null when none stands there.
		[[nodiscard]] const Entry* find(const PlaceKey& target) const;

		/// Whether a spawned harvestable stands at the place `target` names (its cell and def), as marks and memories key it.
		[[nodiscard]] bool holds(const PlaceKey& target) const { return places.contains(target); }

		/// The entries whose point lies in the box from `low`, `size` metres east and south, edges included, appended to
		/// `out` in pool order.
		void inBox(world::WorldPoint low, glm::dvec2 size, std::vector<const Entry*>& out) const;

	  private:
		std::vector<Entry>			 entries;
		std::unordered_map<PlaceKey, std::size_t> places;
		std::array<uint64_t, 3>		 revisions{};
		uint64_t					 scans = 0;
	};

} // namespace ecs
