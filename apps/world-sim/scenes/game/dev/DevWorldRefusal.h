#pragma once

// Why a dev verb leaves the world as it is rather than make a state play could not: each a 400's message led by
// nothing, so the verb names itself, and empty when the verb may go ahead.

#include "scenes/game/world/selection/SelectionTypes.h"

#include <ecs/EntityID.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace assets {
	class AssetRegistry;
	struct ThicknessPreset;
}
namespace construction {
	using FoundationId = std::uint64_t;
	class ConstructionWorld;
}
namespace ecs {
	class PlacedItemIndex;
	class World;
}

namespace world_sim {

	/// The kill verb's: an entity that is not alive, or one that carries a construction record (a foundation, wall,
	/// opening, floor removal, or room) or a field's, which destroying it would leave behind, or a unique item, whose
	/// holder would keep its id: the message names the holder, which ends with what it holds.
	std::string killRefusal(const ecs::World& world, ecs::EntityID entity);

	/// The foundation and walls verbs': a spawned thing (ecs::forEachSpawnedThing) over `footprint` that building
	/// would never take off it. Such a thing with a collider and no harvest is never cleared from a site; with
	/// `skipsClearing`, for what is built on its ground as it stands, a harvestable one would be built over too. Loose
	/// items are moved off a site, and placed items may stand on a floor (what a wall may not cross is
	/// wallItemsRefusal's), so neither is in the way. Names the first such thing by its id.
	std::string standingThingRefusal(
		const ecs::World& world, const assets::AssetRegistry& registry, const world::PointRing& footprint, bool skipsClearing
	);

	/// standingThingRefusal over the band of every segment of the wall chain.
	std::string standingOnWallsRefusal(
		const ecs::World&					  world,
		const assets::AssetRegistry&		  registry,
		const std::vector<world::WorldPoint>& chain,
		std::int64_t						  halfThicknessMm,
		bool								  skipsClearing
	);

	/// The complete verb's: what stands on the ground blueprint `entity` would be built over, a foundation's outline or
	/// a wall's band. Finishing skips the clearing, so a tree counts. Empty for anything not waiting to be built.
	std::string standingOnBlueprintRefusal(
		const ecs::World&					   world,
		const assets::AssetRegistry&		   registry,
		const construction::ConstructionWorld& constructionWorld,
		ecs::EntityID						   entity
	);

	/// The freebuild verb's: standingOnBlueprintRefusal over every blueprint, all of which free build finishes.
	std::string freeBuildRefusal(
		const ecs::World& world, const assets::AssetRegistry& registry, const construction::ConstructionWorld& constructionWorld
	);

	/// Whether foundation `host` will clear its ground before a wall on it is built: only a blueprint does, until its own
	/// building starts. A wall never clears any, so not on a built foundation, and not standing free (host 0).
	bool hostClearsItsGround(const ecs::World& world, construction::FoundationId host);

	/// The walls verb's: a segment of the chain, resolved among the walls standing and its own earlier segments, that
	/// meets a placed item or its clearance, by the wall tool's own test (construction::wallMeetsItems).
	std::string wallItemsRefusal(
		const ecs::PlacedItemIndex&			   items,
		const construction::ConstructionWorld& constructionWorld,
		const std::vector<world::WorldPoint>&  chain,
		std::int64_t						   halfThicknessMm
	);

	/// What select?entity= selects: the selection a click on that entity makes (SelectionSystem), whether or not the
	/// colony has seen its ground. None for one that is not alive or that a click never picks: a construction record's
	/// entity, a crate in a colonist's hands with no spot to be installed at, a thing with no panel or no turn.
	std::optional<Selection> entitySelection(const ecs::World& world, ecs::EntityID entity);

	/// Whether `selection` is of that entity, in which case removing it leaves a panel of nothing.
	bool selectionNames(const Selection& selection, ecs::EntityID entity);

	/// The chain with each end whose wall face lies within 2 mm of an edge of `host` put on the line the wall tool
	/// draws a wall flush with that edge on: a place read from outside is only to the millimetre, so a chain asked
	/// for flush would otherwise stand off the foundation, or a sliver inside it.
	std::vector<world::WorldPoint> flushWithHost(
		const construction::ConstructionWorld& constructionWorld,
		std::vector<world::WorldPoint>		   chain,
		std::int64_t						   halfThicknessMm,
		construction::FoundationId			   host
	);

	/// The walls verb's, for a chain hosted on `host`: no such foundation, or a segment whose band is not on it, or
	/// one too short to be a wall, by the wall tool's own validator. Host 0 is a freestanding chain, and passes.
	std::string wallHostRefusal(
		const construction::ConstructionWorld& constructionWorld,
		const std::vector<world::WorldPoint>&  chain,
		const assets::ThicknessPreset&		   thickness,
		construction::FoundationId			   host
	);

} // namespace world_sim
