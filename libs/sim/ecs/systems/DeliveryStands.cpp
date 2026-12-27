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
			std::vector<world::WorldPoint> ends; // a wall's
			bool						   holdsHim = false;
		};

		/// Which of an area's points to find: all, or the one nearest him.
		enum class Points : std::uint8_t { All, Nearest };

		Area foundationArea(const construction::Foundation& foundation, world::WorldPoint from, Points wanted) {
			const FootprintBounds bounds{foundation.ring, foundation.holes};
			Area				  area;
			if (bounds.millimeters.outer.size() < 3) {
				return area;
			}
			if (bounds.contains(from)) {
				return {.points = {from}, .ends = {}, .holdsHim = true};
			}
			if (wanted == Points::All) {
				const int count = construction::builderSpotCount(
					0.0, construction::ringPerimeterMeters(bounds.millimeters), kMostSpots, 0.0F, kLeastSpacingMeters
				);
				area.points = construction::builderSpots(bounds.ring, count, kInsetMeters, kLeastSpacingMeters, bounds.holes);
			}
			if (bounds.frame.reaches(from)) {
				area.points.push_back(
					bounds.frame.point(assets::nearestPointIn(bounds.millimeters, bounds.frame.meters(from), kInsetMeters))
				);
			}
			return area;
		}

		Area wallArea(
			const construction::ConstructionWorld& topology, const construction::WallSegment& wall, world::WorldPoint from, Points wanted
		) {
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
			if (wanted == Points::All) {
				const double open = length - 2.0 * inset;
				const int	 steps = std::min(static_cast<int>(open / static_cast<double>(kLeastSpacingMeters)), kMostSpots - 1);
				for (int step = 0; step <= steps; ++step) {
					area.points.push_back(along(steps == 0 ? length * 0.5 : inset + open * step / steps));
				}
				area.ends = {start->point, end->point};
			}
			area.points.push_back(along(std::clamp(glm::dot(world::offsetExact(start->point, from), run) / length, inset, length - inset)));
			return area;
		}

		Area areaOf(
			const World& world, const construction::ConstructionWorld* topology, EntityID site, world::WorldPoint from, Points wanted
		) {
			if (topology == nullptr || !takesDeliveriesAnywhere(world, site)) {
				return {};
			}
			const auto* structure = world.getComponent<Structure>(site);
			if (structure->kind == StructureKind::Wall) {
				const construction::WallSegment* wall = topology->getSegment(structure->graphId);
				return wall != nullptr ? wallArea(*topology, *wall, from, wanted) : Area{};
			}
			const construction::Foundation* foundation = topology->get(structure->graphId);
			return foundation != nullptr ? foundationArea(*foundation, from, wanted) : Area{};
		}

		std::optional<world::WorldPoint>
		standBeside(const NavigationSystem& navigation, const Deliverer& who, const world::WorldPoint& point) {
			return routeEndAt(navigation, nullptr, who.position, who.label, who.radiusMeters, point);
		}

		/// standBeside, on the point's side of every built wall: a point in one is stood beside on either side of it.
		std::optional<world::WorldPoint>
		standOnItsSide(const NavigationSystem& navigation, const Deliverer& who, const world::WorldPoint& point) {
			const std::optional<world::WorldPoint> stand = standBeside(navigation, who, point);
			return stand.has_value() && (*stand == point || !navigation.wallBlocksReach(point, *stand)) ? stand : std::nullopt;
		}

		/// standOnItsSide, no farther off than a disc's width: a point in a tree is stood beside anywhere round it, which is no
		/// longer that point of the site.
		std::optional<world::WorldPoint> standAt(const NavigationSystem& navigation, const Deliverer& who, const world::WorldPoint& point) {
			const std::optional<world::WorldPoint> stand = standOnItsSide(navigation, who, point);
			return stand.has_value() && world::distanceMeters(point, *stand) <= 2.0F * who.radiusMeters ? stand : std::nullopt;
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
		Area area = areaOf(world, topology, site, who.position, Points::All);
		if (area.points.empty() || area.holdsHim) {
			return area.points;
		}
		std::ranges::stable_sort(area.points, {}, [&](const world::WorldPoint& point) { return world::distanceMeters(who.position, point); });
		if (navigation == nullptr || !navigation->hasMesh()) {
			area.points.resize(1);
			return area.points;
		}
		std::vector<world::WorldPoint> stands;
		for (const world::WorldPoint& point : area.points) {
			if (stands.size() == most) {
				break;
			}
			if (const std::optional<world::WorldPoint> stand = standAt(*navigation, who, point)) {
				stands.push_back(*stand);
			}
		}
		if (stands.size() < most) {
			if (const std::optional<world::WorldPoint> stand = standOnItsSide(*navigation, who, centre)) {
				stands.push_back(*stand);
			}
		}
		if (stands.empty()) {
			for (const world::WorldPoint& end : area.ends) {
				if (const std::optional<world::WorldPoint> stand = standAt(*navigation, who, end); stand.has_value() && stands.size() < most) {
					stands.push_back(*stand);
				}
			}
		}
		if (stands.empty()) {
			if (const std::optional<world::WorldPoint> stand = standBeside(*navigation, who, centre)) {
				stands.push_back(*stand);
			}
		}
		return stands;
	}

	std::optional<world::WorldPoint> DeliveryReach::nearestStand(
		const World&						   world,
		const construction::ConstructionWorld* topology,
		const NavigationSystem&				   navigation,
		EntityID							   site,
		world::WorldPoint					   centre,
		const Deliverer&					   who
	) {
		if (topology == nullptr || !takesDeliveriesAnywhere(world, site)) {
			return std::nullopt;
		}
		const Area nearest = areaOf(world, topology, site, who.position, Points::Nearest);
		if (nearest.holdsHim) {
			return who.position;
		}
		if (!nearest.points.empty()) {
			if (const std::optional<world::WorldPoint> stand = standAt(navigation, who, nearest.points.front())) {
				return stand;
			}
		}
		const ReadFrom now{
			.meshEpoch = navigation.navMesh().epoch(),
			.topology = topology,
			.topologyVersion = topology->version(),
			.closedDoors = navigation.closedDoorsRevision(),
		};
		if (readFrom != now) {
			readFrom = now;
			outOfReach.clear();
		}
		const Asked asked{.site = site, .centre = centre, .label = who.label, .radiusMeters = who.radiusMeters};
		if (std::ranges::find(outOfReach, asked) != outOfReach.end()) {
			return std::nullopt;
		}
		++scanCount;
		const std::vector<world::WorldPoint> stands = deliveryStands(world, topology, &navigation, site, centre, who, 1);
		if (stands.empty()) {
			outOfReach.push_back(asked);
			return std::nullopt;
		}
		return stands.front();
	}

} // namespace ecs
