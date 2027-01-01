#pragma once

// Where something is planned and not yet built: a foundation or a wall still a blueprint, or an item waiting to be set up.
// Everybody knows where, since it is the player's order.

#include "ConstructionWorld.h"

#include <ecs/PlacedItemIndex.h>
#include <world/coordinates/WorldPoint.h>

#include <vector>

namespace construction {

	class PlannedGround {
	  public:
		/// What is planned within `meters` of `about`; either source may be null. Good until either changes.
		PlannedGround(const ConstructionWorld* drawn, const ecs::PlacedItemIndex* items, world::WorldPoint about, float meters);

		[[nodiscard]] bool empty() const { return floors.empty() && walls.empty() && waiting.empty(); }
		/// How far `point` lies from the nearest of it, 0 on it: a wall's whole thickness, a floor's holes left out, and an
		/// item's use areas with its body. Infinite with none.
		[[nodiscard]] float metersFrom(world::WorldPoint point) const;

	  private:
		const ConstructionWorld*						 drawn;
		std::vector<const Foundation*>					 floors;
		std::vector<const WallSegment*>					 walls;
		std::vector<const ecs::PlacedItemIndex::Entry*> waiting;
	};

} // namespace construction
