#include "scenes/game/dev/TestBase.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DevJson.h"
#include "scenes/game/world/construction/DrawingSystem.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionValidator.h>
#include <core/Vec2i64.h>
#include <ecs/World.h>
#include <ecs/systems/ConstructionSystem.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <sstream>
#include <tuple>

namespace world_sim {

	namespace {

		// Two buildings at the largest room and the steepest turn have 13.6 m between their farthest corners, so a 15 m
		// pitch keeps neighbours apart at any angle.
		constexpr float kCellPitchMeters = 15.0F;
		constexpr float kFoundationMarginMeters = 1.0F;
		constexpr float kDoorstepMeters = 1.5F;
		constexpr float kRoomHalfWidthMeters = 3.5F;
		constexpr float kRoomHalfDepthMeters = 2.5F;
		constexpr float kRoomGrowthMeters = 0.5F;
		constexpr int	kRoomWidthVariants = 3;
		constexpr int	kRoomDepthVariants = 2;
		constexpr std::array<float, 5> kFreeAngles = {17.0F, 31.0F, 52.0F, 63.0F, 74.0F};

		cedar::Vec2 turned(cedar::Vec2 offset, float degrees, cedar::Vec2 centre) {
			const float radians = degrees * std::numbers::pi_v<float> / 180.0F;
			const float cosine = std::cos(radians);
			const float sine = std::sin(radians);
			return {centre.x + offset.x * cosine - offset.y * sine, centre.y + offset.x * sine + offset.y * cosine};
		}

		std::vector<cedar::Vec2> cornersOf(cedar::Vec2 centre, float degrees, float halfWidth, float halfDepth) {
			return {
				turned({-halfWidth, -halfDepth}, degrees, centre),
				turned({halfWidth, -halfDepth}, degrees, centre),
				turned({halfWidth, halfDepth}, degrees, centre),
				turned({-halfWidth, halfDepth}, degrees, centre),
			};
		}

		// The segment on `foundation` whose middle is nearest `point`.
		// `point` is metres in `frame`.
		construction::SegmentId wallNearest(
			const construction::ConstructionWorld& world, const world::Frame& frame, construction::FoundationId foundation, cedar::Vec2 point
		) {
			construction::SegmentId best = construction::kInvalidSegment;
			double					bestDistance = std::numeric_limits<double>::max();
			for (const construction::SegmentId id : world.segmentsOnFoundation(foundation)) {
				const construction::WallSegment* segment = world.getSegment(id);
				const construction::Vertex*		 start = segment != nullptr ? world.getVertex(segment->v0) : nullptr;
				const construction::Vertex*		 end = segment != nullptr ? world.getVertex(segment->v1) : nullptr;
				if (start == nullptr || end == nullptr) {
					continue;
				}
				const glm::vec2 from = frame.meters(start->point);
				const glm::vec2 to = frame.meters(end->point);
				const double	middleX = (static_cast<double>(from.x) + static_cast<double>(to.x)) * 0.5;
				const double	middleY = (static_cast<double>(from.y) + static_cast<double>(to.y)) * 0.5;
				const double distance = std::hypot(middleX - static_cast<double>(point.x), middleY - static_cast<double>(point.y));
				if (distance < bestDistance) {
					bestDistance = distance;
					best = id;
				}
			}
			return best;
		}

		// A place as the dev API prints it: metres from the landing.
		std::string placeText(world::WorldPoint point) {
			const glm::dvec2 meters = devMetersFromLanding(point);
			return "(" + std::to_string(static_cast<float>(meters.x)) + ", " + std::to_string(static_cast<float>(meters.y)) + ")";
		}

		std::string describe(const TestBaseBuilding& building) {
			return "building " + std::to_string(building.rank) + " at " + placeText(building.frame.point(glm::vec2(building.centre)));
		}


		// Metres in `frame` as the lattice points construction stores.
		world::PointRing pointsOf(const world::Frame& frame, const std::vector<cedar::Vec2>& ring) {
			world::PointRing points;
			points.reserve(ring.size());
			for (const cedar::Vec2 point : ring) {
				points.push_back(frame.point(geometry::quantize(point)));
			}
			return points;
		}
	} // namespace

	std::vector<cedar::Vec2> testBaseCells(cedar::Vec2 at, int count) {
		const int reach = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(std::max(count, 1))))) + 1;
		std::vector<std::pair<int, int>> offsets; // column, row
		for (int row = -reach; row <= reach; ++row) {
			for (int column = -reach; column <= reach; ++column) {
				offsets.emplace_back(column, row);
			}
		}
		std::sort(offsets.begin(), offsets.end(), [](const std::pair<int, int>& first, const std::pair<int, int>& second) {
			const int firstDistance = first.first * first.first + first.second * first.second;
			const int secondDistance = second.first * second.first + second.second * second.second;
			return std::tie(firstDistance, first.second, first.first) < std::tie(secondDistance, second.second, second.first);
		});
		std::vector<cedar::Vec2> cells;
		for (int rank = 0; rank < count; ++rank) {
			const auto [column, row] = offsets[static_cast<std::size_t>(rank)];
			cells.push_back({at.x + static_cast<float>(column) * kCellPitchMeters, at.y + static_cast<float>(row) * kCellPitchMeters});
		}
		return cells;
	}

	TestBaseBuilding testBaseBuilding(cedar::Vec2 centre, int rank) {
		TestBaseBuilding building;
		building.rank = rank;
		building.centre = centre;
		building.turnDegrees = rank % 2 == 0 ? 0.0F : kFreeAngles[static_cast<std::size_t>(rank / 2) % kFreeAngles.size()];
		const float halfWidth = kRoomHalfWidthMeters + static_cast<float>(rank % kRoomWidthVariants) * kRoomGrowthMeters;
		const float halfDepth = kRoomHalfDepthMeters + static_cast<float>(rank % kRoomDepthVariants) * kRoomGrowthMeters;
		building.footprint = cornersOf(centre, building.turnDegrees, halfWidth + kFoundationMarginMeters, halfDepth + kFoundationMarginMeters);
		building.room = cornersOf(centre, building.turnDegrees, halfWidth, halfDepth);
		building.doorAt = turned({0.0F, halfDepth}, building.turnDegrees, centre);
		building.doorstepOutside = turned({0.0F, halfDepth + kDoorstepMeters}, building.turnDegrees, centre);
		building.doorstepInside = turned({0.0F, halfDepth - kDoorstepMeters}, building.turnDegrees, centre);
		return building;
	}

	TestBaseResult buildTestBase(
		DrawingSystem& drawing, ecs::World& world, world::WorldPoint at, int wanted, const std::function<std::string(const TestBaseBuilding&)>& groundRefusal
	) {
		TestBaseResult result;
		auto&		constructionWorld = drawing.world();
		const auto& registry = assets::ConstructionRegistry::Get();
		// The base is laid out and judged in a frame at its centre.
		const world::Frame						  frame = world::Frame::at(at);
		const construction::ConstructionValidator validator(registry.constraints(), constructionWorld, frame);
		std::vector<TestBaseBuilding> plan;
		const std::vector<cedar::Vec2> cells = testBaseCells(frame.meters(at), wanted);
		for (int rank = 0; rank < wanted; ++rank) {
			TestBaseBuilding building = testBaseBuilding(cells[static_cast<std::size_t>(rank)], rank);
			building.frame = frame;
			std::string reason = groundRefusal(building);
			if (reason.empty()) {
				if (const std::string material = foundationMaterialRefusal("Wood"); !material.empty()) {
					reason = "foundation: " + material;
				} else {
					const geometry::Ring				 footprint = frame.millimeters(pointsOf(frame, building.footprint));
					const construction::ValidationResult ring = validator.validateRing(footprint, "Wood");
					const std::string					 why =
						ring.ok() ? drawing.foundations().overlapRefusal(frame, footprint) : construction::validationReason(ring.code);
					reason = why.empty() ? std::string() : "foundation: " + why;
				}
			}
			if (!reason.empty()) {
				result.refused.push_back({rank, frame.point(glm::vec2(building.centre)), std::move(reason)});
			}
			plan.push_back(std::move(building));
		}
		if (!result.refused.empty()) {
			return result;
		}

		const auto* doorType = registry.getOpeningType("Door");
		const auto stop = [&result](const TestBaseBuilding& building, const std::string& why) {
			result.error = describe(building) + ": " + why + "; the base is partly built (" + std::to_string(result.buildings.size()) + " of its buildings are complete)";
			return result;
		};

		for (const TestBaseBuilding& building : plan) {
			const geometry::Ring				 footprint = constructionWorld.fitted(frame, frame.millimeters(pointsOf(frame, building.footprint)));
			const construction::CommitResult foundation = constructionWorld.commitFoundation(frame, footprint, "Wood");
			if (!foundation.ok()) {
				return stop(building, "the foundation was rejected (status " + std::to_string(static_cast<int>(foundation.status)) + ")");
			}
			result.foundations.push_back(foundation.id);
			const ecs::EntityID entity = drawing.foundations().spawnBlueprintEntity(foundation.id);
			if (entity == ecs::kInvalidEntity) {
				return stop(building, "its foundation has no blueprint entity");
			}
			world.getSystem<ecs::ConstructionSystem>().forceCompleteBlueprint(entity);
			const construction::Foundation* placed = constructionWorld.get(foundation.id);
			if (placed == nullptr || placed->state != construction::FoundationState::Built) {
				return stop(building, "its foundation did not complete");
			}

			std::vector<world::WorldPoint> loop;
			for (const cedar::Vec2 corner : building.room) {
				loop.push_back(frame.point(glm::vec2(corner)));
			}
			loop.push_back(loop.front());
			const DrawingSystem::DevWallCommit walls = drawing.devCommitWalls(loop, "Wood", "Standard", foundation.id, true);
			if (walls.committed != static_cast<int>(building.room.size())) {
				return stop(building, "only " + std::to_string(walls.committed) + " of its 4 walls were committed");
			}
			for (const construction::SegmentId id : constructionWorld.segmentsOnFoundation(foundation.id)) {
				result.walls.push_back(id);
			}

			const construction::SegmentId southWall = wallNearest(constructionWorld, frame, foundation.id, building.doorAt);
			if (southWall == construction::kInvalidSegment || doorType == nullptr) {
				return stop(building, "no south wall to hold its door");
			}
			const std::string&					 doorThickness = registry.defaultOpeningThickness();
			const construction::ValidationResult door =
				validator.validateNewOpening(southWall, 0.5F, doorType->name, doorType->material, doorThickness);
			if (!door.ok()) {
				return stop(building, "its door was refused: " + construction::validationReason(door.code));
			}
			const construction::OpeningId doorId = drawing.devCommitOpening(southWall, 0.5F, "Door", doorThickness, true);
			if (doorId == construction::kInvalidOpening) {
				return stop(building, "its door was not committed");
			}
			result.doors.push_back(doorId);
			result.buildings.push_back(building);
		}
		return result;
	}

	std::string testBaseFailure(const TestBaseResult& result) {
		if (!result.refused.empty()) {
			std::string message = "test-base: nothing was built; " + std::to_string(result.refused.size()) + " cell(s) refused:";
			for (const TestBaseRefusal& refusal : result.refused) {
				message += " [rank " + std::to_string(refusal.rank) + " at " + placeText(refusal.centre) + ": " +
						   refusal.reason + "]";
			}
			return message;
		}
		return result.error.empty() ? std::string() : "test-base: " + result.error;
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
		out << ",\"buildings\":" << result.buildings.size() << ",\"colonists\":" << colonists;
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
