#pragma once

// Why a dev verb leaves the world as it is rather than make a state play could not: each a 400's message led by
// nothing, so the verb names itself, and empty when the verb may go ahead.

#include "scenes/game/world/selection/SelectionTypes.h"

#include <ecs/EntityID.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <optional>
#include <string>

namespace assets {
	class AssetRegistry;
	struct ThicknessPreset;
}
namespace construction {
	using FoundationId = std::uint64_t;
	class ConstructionWorld;
}
namespace ecs {
	class World;
}

namespace world_sim {

	/// The kill verb's: an entity that is not alive, or one that carries a construction record (a foundation, wall,
	/// opening, floor removal, or room), which destroying it would leave behind.
	std::string killRefusal(const ecs::World& world, ecs::EntityID entity);

	/// The foundation and walls verbs': a spawned thing (ecs::forEachSpawnedThing) over `footprint` that building
	/// would never take off it. Such a thing with a collider and no harvest is never cleared from a site; with
	/// `built`, which skips the clearing, a harvestable one would be built over too. Placed items may stand on a
	/// floor, and loose items are moved off a site, so neither is in the way. Names the first such thing by its id.
	std::string
	standingThingRefusal(const ecs::World& world, const assets::AssetRegistry& registry, const world::PointRing& footprint, bool built);

	/// standingThingRefusal over the band of every segment of the wall chain.
	std::string standingOnWallsRefusal(
		const ecs::World&					  world,
		const assets::AssetRegistry&		  registry,
		const std::vector<world::WorldPoint>& chain,
		std::int64_t						  halfThicknessMm,
		bool								  built
	);

	/// What select?entity= selects: the selection a click on that entity would make. None for one that is not alive or
	/// has no panel of its own, a construction record's entity included.
	std::optional<Selection> entitySelection(const ecs::World& world, ecs::EntityID entity);

	/// The walls verb's, for a chain hosted on `host`: no such foundation, or a segment whose band is not on it, or
	/// one too short to be a wall, by the wall tool's own validator. Host 0 is a freestanding chain, and passes.
	std::string wallHostRefusal(
		const construction::ConstructionWorld& constructionWorld,
		const std::vector<world::WorldPoint>&  chain,
		const assets::ThicknessPreset&		   thickness,
		construction::FoundationId			   host
	);

} // namespace world_sim
