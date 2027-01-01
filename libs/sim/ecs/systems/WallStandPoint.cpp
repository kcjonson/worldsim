#include "WallStandPoint.h"

#include "ActionSystem.h"
#include "NavigationSystem.h"

#include <glm/geometric.hpp>

#include <algorithm>

namespace ecs {

	std::optional<world::WorldPoint> wallStandPoint(const construction::WallStand& stand, float agentRadius, const NavigationSystem& nav) {
		std::optional<world::WorldPoint> close;
		for (const world::WorldPoint& point : stand.standPoints(agentRadius)) {
			const std::optional<world::WorldPoint> snapped = nav.nearestPathablePoint(point, agentRadius);
			if (!snapped.has_value() || !stand.serves(*snapped, point, agentRadius)) {
				continue;
			}
			// A walk ends within reach of its place: nearer the line than that, it can end with him still in what the wall shuts in.
			if (stand.shutRegion == nullptr ||
				glm::dot(world::offset(stand.midpoint, *snapped), stand.outward) > ActionSystem::kActionReachMeters) {
				return snapped;
			}
			if (!close.has_value()) {
				close = snapped;
			}
		}
		return close;
	}

	bool noGroundToBuildFrom(std::span<const construction::WallStand> stands, float agentRadius, const NavigationSystem& nav) {
		return !stands.empty() && nav.hasMesh() && std::none_of(stands.begin(), stands.end(), [&](const construction::WallStand& stand) {
				   return wallStandPoint(stand, agentRadius, nav).has_value();
			   });
	}

} // namespace ecs
