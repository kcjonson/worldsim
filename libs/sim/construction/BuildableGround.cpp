#include "BuildableGround.h"

#include "../ecs/systems/NavigationSystem.h"
#include "../ecs/systems/PlayerVisibilitySystem.h"

#include <globe/Place.h>
#include <world/coordinates/WorldGrid.h>
#include <worldgen/globe/LandingRules.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cmath>

namespace construction {

	bool tooCloseToPole(const world::WorldPoint& point) {
		const glm::dvec3 way(geometry::globe::directionOf(point.place()));
		// The arc from the axis: an arccosine loses the metres this near to it.
		const double fromAxis = std::atan2(glm::length(glm::dvec2(way)), std::abs(way.z));
		const double radiusMeters = static_cast<double>(world::WorldGrid::active().planet().radiusMillimeters()) / 1000.0;
		return fromAxis * radiusMeters < worldgen::kUnbuildablePoleMeters;
	}

	std::string
	groundRefusal(const ecs::PlayerVisibilitySystem* visibility, const ecs::NavigationSystem* navigation, const world::PointRing& outline) {
		if (visibility != nullptr && !visibility->covers(outline)) {
			return "the area is unexplored";
		}
		switch (navigation != nullptr ? navigation->areaOnceCleared(outline) : ecs::Buildability::Buildable) {
			case ecs::Buildability::Unbuildable:
				return "not on buildable ground";
			case ecs::Buildability::NotMeshed:
				return "no colonist has been near enough";
			case ecs::Buildability::Buildable:
				break;
		}
		return {};
	}

} // namespace construction
