#include "DeliveryStands.h"

#include "NavigationSystem.h"
#include "UseRoom.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"

#include <assets/UseAreaRoom.h>
#include <construction/BuilderSpots.h>
#include <construction/ConstructionWorld.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace ecs {

	namespace {
		// In from a foundation's edge and a wall's ends, clear of a wall standing there, and past the runner's reach, so he
		// ends on the floor.
		constexpr float kInsetMeters = 0.5F;
		constexpr float kLeastSpacingMeters = 1.0F;
		constexpr int	kMostSpots = 30;

		struct Area {
			std::vector<world::WorldPoint> points;
			bool						   holdsHim = false;
		};

		Area foundationArea(const construction::Foundation& foundation, world::WorldPoint from) {
			const FootprintBounds bounds{foundation.ring, foundation.holes};
			Area				  area;
			if (bounds.millimeters.outer.size() < 3) {
				return area;
			}
			if (bounds.contains(from)) {
				return {.points = {from}, .holdsHim = true};
			}
			const int count = construction::builderSpotCount(
				0.0, construction::ringPerimeterMeters(bounds.millimeters), kMostSpots, 0.0F, kLeastSpacingMeters
			);
			area.points = construction::builderSpots(bounds.ring, count, kInsetMeters, kLeastSpacingMeters, bounds.holes);
			if (bounds.frame.reaches(from)) {
				area.points.push_back(
					bounds.frame.point(assets::nearestPointIn(bounds.millimeters, bounds.frame.meters(from), kInsetMeters))
				);
			}
			return area;
		}

		Area wallArea(const construction::ConstructionWorld& topology, const construction::WallSegment& wall, world::WorldPoint from) {
			const construction::Vertex* start = topology.getVertex(wall.v0);
			const construction::Vertex* end = topology.getVertex(wall.v1);
			Area						area;
			if (start == nullptr || end == nullptr) {
				return area;
			}
			const glm::dvec2 run = world::offsetExact(start->point, end->point);
			const double	 length = glm::length(run);
			const double	 inset = std::min(static_cast<double>(kInsetMeters), length * 0.5);
			if (length <= 0.0) {
				return area;
			}
			const auto along = [&](double meters) {
				return world::lerp(start->point, end->point, meters / length);
			};
			const double open = length - 2.0 * inset;
			const int	 steps = std::min(static_cast<int>(open / static_cast<double>(kLeastSpacingMeters)), kMostSpots - 1);
			for (int step = 0; step <= steps; ++step) {
				area.points.push_back(along(steps == 0 ? length * 0.5 : inset + open * step / steps));
			}
			area.points.push_back(along(std::clamp(glm::dot(world::offsetExact(start->point, from), run) / length, inset, length - inset)));
			return area;
		}

		Area areaOf(const World& world, const construction::ConstructionWorld* topology, EntityID site, world::WorldPoint from) {
			if (topology == nullptr || !takesDeliveriesAnywhere(world, site)) {
				return {};
			}
			const auto* structure = world.getComponent<Structure>(site);
			if (structure->kind == StructureKind::Wall) {
				const construction::WallSegment* wall = topology->getSegment(structure->graphId);
				return wall != nullptr ? wallArea(*topology, *wall, from) : Area{};
			}
			const construction::Foundation* foundation = topology->get(structure->graphId);
			return foundation != nullptr ? foundationArea(*foundation, from) : Area{};
		}
	} // namespace

	bool takesDeliveriesAnywhere(const World& world, EntityID site) {
		if (site == kInvalidEntity || !world.isAlive(site)) {
			return false;
		}
		const auto* structure = world.getComponent<Structure>(site);
		const auto* blueprint = world.getComponent<StructureBlueprint>(site);
		return structure != nullptr && blueprint != nullptr && !blueprint->demolishing &&
			   blueprint->phase != StructureBlueprint::BuildPhase::Complete &&
			   (structure->kind == StructureKind::Foundation || structure->kind == StructureKind::Wall);
	}

	std::vector<world::WorldPoint> deliveryStands(
		const World&						   world,
		const construction::ConstructionWorld* topology,
		const NavigationSystem*				   navigation,
		EntityID							   site,
		world::WorldPoint					   centre,
		const Deliverer&					   who,
		std::size_t							   most
	) {
		Area area = areaOf(world, topology, site, who.position);
		if (area.points.empty() || area.holdsHim) {
			return area.points;
		}
		std::ranges::sort(area.points, {}, [&](const world::WorldPoint& point) { return world::distanceMeters(who.position, point); });
		if (navigation == nullptr || !navigation->hasMesh()) {
			area.points.resize(1);
			return area.points;
		}
		std::vector<world::WorldPoint> stands;
		for (const world::WorldPoint& point : area.points) {
			if (stands.size() == most) {
				break;
			}
			// A point in a built wall is stood beside on either side of it, and one in a tree anywhere round it: neither is
			// this point of the site.
			const std::optional<world::WorldPoint> stand =
				routeEndAt(*navigation, nullptr, who.position, who.label, who.radiusMeters, point);
			if (stand.has_value() && world::distanceMeters(point, *stand) <= 2.0F * who.radiusMeters &&
				(*stand == point || !navigation->wallBlocksReach(point, *stand))) {
				stands.push_back(*stand);
			}
		}
		if (stands.size() < most) {
			if (const std::optional<world::WorldPoint> stand =
					routeEndAt(*navigation, nullptr, who.position, who.label, who.radiusMeters, centre)) {
				stands.push_back(*stand);
			}
		}
		return stands;
	}

} // namespace ecs
