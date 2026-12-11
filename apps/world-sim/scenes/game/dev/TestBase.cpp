#include "scenes/game/dev/TestBase.h"

#include "scenes/game/dev/DevJson.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionValidator.h>
#include <core/Vec2i64.h>
#include <ecs/World.h>
#include <ecs/systems/ConstructionSystem.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <sstream>

namespace world_sim {

	namespace {

		constexpr float kCellPitchMeters = 18.0F;
		constexpr float kFoundationMarginMeters = 1.0F;
		constexpr float kDoorstepMeters = 1.5F;
		constexpr float kPi = 3.14159265F;
		constexpr std::array<float, 5> kFreeAngles = {17.0F, 31.0F, 52.0F, 63.0F, 74.0F};

		Foundation::Vec2 turned(Foundation::Vec2 offset, float degrees, Foundation::Vec2 centre) {
			const float radians = degrees * kPi / 180.0F;
			const float cosine = std::cos(radians);
			const float sine = std::sin(radians);
			return {centre.x + offset.x * cosine - offset.y * sine, centre.y + offset.x * sine + offset.y * cosine};
		}

		std::vector<Foundation::Vec2> cornersOf(Foundation::Vec2 centre, float degrees, float halfWidth, float halfDepth) {
			return {
				turned({-halfWidth, -halfDepth}, degrees, centre),
				turned({halfWidth, -halfDepth}, degrees, centre),
				turned({halfWidth, halfDepth}, degrees, centre),
				turned({-halfWidth, halfDepth}, degrees, centre),
			};
		}

		// The segment on `foundation` whose middle is nearest `point`.
		construction::SegmentId wallNearest(const construction::ConstructionWorld& world, construction::FoundationId foundation, Foundation::Vec2 point) {
			construction::SegmentId best = construction::kInvalidSegment;
			double					bestDistance = std::numeric_limits<double>::max();
			for (const construction::SegmentId id : world.segmentsOnFoundation(foundation)) {
				const construction::WallSegment* segment = world.getSegment(id);
				const construction::Vertex*		 start = segment != nullptr ? world.getVertex(segment->v0) : nullptr;
				const construction::Vertex*		 end = segment != nullptr ? world.getVertex(segment->v1) : nullptr;
				if (start == nullptr || end == nullptr) {
					continue;
				}
				const double middleX = (static_cast<double>(start->pos.x) + static_cast<double>(end->pos.x)) * 0.5e-3;
				const double middleY = (static_cast<double>(start->pos.y) + static_cast<double>(end->pos.y)) * 0.5e-3;
				const double distance = std::hypot(middleX - static_cast<double>(point.x), middleY - static_cast<double>(point.y));
				if (distance < bestDistance) {
					bestDistance = distance;
					best = id;
				}
			}
			return best;
		}

	} // namespace

	Foundation::Vec2 testBaseCellCentre(Foundation::Vec2 at, int cell, int columns) {
		const float middle = static_cast<float>(columns - 1) * 0.5F;
		return {
			at.x + (static_cast<float>(cell % columns) - middle) * kCellPitchMeters,
			at.y + (static_cast<float>(cell / columns) - middle) * kCellPitchMeters,
		};
	}

	TestBaseBuilding testBaseBuilding(Foundation::Vec2 centre, int ordinal) {
		TestBaseBuilding building;
		building.centre = centre;
		building.turnDegrees = ordinal % 2 == 0 ? 0.0F : kFreeAngles[static_cast<std::size_t>(ordinal / 2) % kFreeAngles.size()];
		const float halfWidth = 3.5F + static_cast<float>(ordinal % 3) * 0.5F;
		const float halfDepth = 2.5F + static_cast<float>(ordinal % 2) * 0.5F;
		building.footprint = cornersOf(centre, building.turnDegrees, halfWidth + kFoundationMarginMeters, halfDepth + kFoundationMarginMeters);
		building.room = cornersOf(centre, building.turnDegrees, halfWidth, halfDepth);
		building.doorAt = turned({0.0F, halfDepth}, building.turnDegrees, centre);
		building.doorstepOutside = turned({0.0F, halfDepth + kDoorstepMeters}, building.turnDegrees, centre);
		building.doorstepInside = turned({0.0F, halfDepth - kDoorstepMeters}, building.turnDegrees, centre);
		return building;
	}

	TestBaseResult buildTestBase(
		DrawingSystem& drawing, ecs::World& world, Foundation::Vec2 at, int wanted, const std::function<bool(const TestBaseBuilding&)>& groundTakes
	) {
		TestBaseResult result;
		const int	   cellsToTry = wanted * 4;
		const int	   columns = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(cellsToTry)))));
		auto&		   constructionWorld = drawing.world();
		const auto&	   registry = assets::ConstructionRegistry::Get();
		const construction::ConstructionValidator validator(registry.constraints(), constructionWorld);

		std::vector<int> order(static_cast<std::size_t>(columns) * static_cast<std::size_t>(columns));
		std::iota(order.begin(), order.end(), 0);
		const auto distanceFromMiddle = [&](int cell) {
			const Foundation::Vec2 centre = testBaseCellCentre(at, cell, columns);
			return std::hypot(centre.x - at.x, centre.y - at.y);
		};
		std::stable_sort(order.begin(), order.end(), [&](int first, int second) { return distanceFromMiddle(first) < distanceFromMiddle(second); });
		order.resize(std::min(order.size(), static_cast<std::size_t>(cellsToTry)));

		for (const int cell : order) {
			if (static_cast<int>(result.buildings.size()) >= wanted) {
				break;
			}
			const TestBaseBuilding building = testBaseBuilding(testBaseCellCentre(at, cell, columns), static_cast<int>(result.buildings.size()));
			if (!groundTakes(building)) {
				++result.cellsSkipped;
				continue;
			}
			const construction::CommitResult foundation = constructionWorld.commitFoundation(building.footprint, "Wood");
			if (!foundation.ok()) {
				++result.cellsSkipped;
				continue;
			}
			const ecs::EntityID entity = drawing.spawnBlueprintEntity(foundation.id);
			if (entity != ecs::kInvalidEntity) {
				world.getSystem<ecs::ConstructionSystem>().forceCompleteBlueprint(entity);
			}
			result.foundations.push_back(foundation.id);

			std::vector<Foundation::Vec2> loop = building.room;
			loop.push_back(loop.front());
			drawing.devCommitWalls(loop, "Wood", "Standard", foundation.id, true);
			for (const construction::SegmentId id : constructionWorld.segmentsOnFoundation(foundation.id)) {
				result.walls.push_back(id);
			}

			const construction::SegmentId southWall = wallNearest(constructionWorld, foundation.id, building.doorAt);
			if (southWall != construction::kInvalidSegment) {
				const auto* doorType = registry.getOpeningType("Door");
				if (doorType != nullptr && validator.validateOpening(southWall, 0.5F, doorType->name, doorType->material).ok()) {
					const construction::OpeningId door = drawing.devCommitOpening(southWall, 0.5F, "Door", true);
					if (door != construction::kInvalidOpening) {
						result.doors.push_back(door);
					}
				}
			}
			result.buildings.push_back(building);
		}
		return result;
	}

	std::string testBaseJson(const TestBaseResult& result, int colonists) {
		const auto list = [](std::ostringstream& out, const char* name, const auto& ids) {
			out << ",\"" << name << "\":[";
			for (std::size_t i = 0; i < ids.size(); ++i) {
				out << (i > 0 ? "," : "") << static_cast<unsigned long long>(ids[i]);
			}
			out << "]";
		};
		std::ostringstream out;
		out << ",\"buildings\":" << result.buildings.size() << ",\"cellsSkipped\":" << result.cellsSkipped << ",\"colonists\":" << colonists;
		list(out, "foundations", result.foundations);
		list(out, "walls", result.walls);
		list(out, "doors", result.doors);
		out << ",\"turnDegrees\":[";
		for (std::size_t i = 0; i < result.buildings.size(); ++i) {
			out << (i > 0 ? "," : "") << jsonNumber(static_cast<double>(result.buildings[i].turnDegrees));
		}
		out << "]";
		return out.str();
	}

} // namespace world_sim
