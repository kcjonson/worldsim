#include "PlannedGround.h"

#include "OpeningGeometry.h"

#include <predicates/Predicates.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>

namespace construction {

	namespace {
		/// No wall is this thick either side of its line, which is what the search for one goes by.
		constexpr double kWallSideMeters = 1.0;

		[[nodiscard]] double millimetersToEdge(glm::dvec2 point, const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
			const glm::dvec2 from{static_cast<double>(start.x), static_cast<double>(start.y)};
			const glm::dvec2 edge = glm::dvec2{static_cast<double>(end.x), static_cast<double>(end.y)} - from;
			const double	 squared = glm::dot(edge, edge);
			const double	 along = squared > 0.0 ? glm::clamp(glm::dot(point - from, edge) / squared, 0.0, 1.0) : 0.0;
			return glm::length(point - from - edge * along);
		}

		[[nodiscard]] double millimetersToOutline(glm::dvec2 point, const geometry::Ring& ring) {
			double nearest = std::numeric_limits<double>::infinity();
			for (std::size_t index = 0; index < ring.size(); ++index) {
				nearest = std::min(nearest, millimetersToEdge(point, ring[index], ring[(index + 1) % ring.size()]));
			}
			return nearest;
		}
	} // namespace

	PlannedGround::PlannedGround(const ConstructionWorld* drawnWorld, const ecs::PlacedItemIndex* items, world::WorldPoint about, float meters)
		: drawn(drawnWorld) {
		if (drawn != nullptr) {
			const auto take = [this](const WallSegment& wall) {
				if (!isBuilt(wall)) {
					walls.push_back(&wall);
				}
			};
			drawn->visitPiecesNear(about, static_cast<double>(meters) + kWallSideMeters, [&](const Foundation* floor, const WallSegment* wall) {
				if (wall != nullptr) {
					take(*wall);
				} else if (floor->state == FoundationState::Blueprint) {
					// Walls are planned on it too, and lie within it.
					floors.push_back(floor);
				} else {
					// The visit leaves out the walls a floor covers.
					for (const SegmentId id : drawn->segmentsOnFoundation(floor->id)) {
						take(*drawn->getSegment(id));
					}
				}
				return false;
			});
		}
		if (items != nullptr) {
			const glm::vec2 reach{meters, meters};
			items->query(world::Frame::at(about), -reach, reach, waiting);
			std::erase_if(waiting, [](const ecs::PlacedItemIndex::Entry* item) { return !item->pending; });
		}
	}

	float PlannedGround::metersFrom(world::WorldPoint point) const {
		double nearest = std::numeric_limits<double>::infinity();
		for (const Foundation* floor : floors) {
			const world::Frame& frame = drawn->structureFrame(floor->structure);
			if (!frame.reaches(point)) {
				continue;
			}
			const geometry::Vec2i64 rounded = frame.millimeters(point);
			const auto				isIn = [&rounded](const geometry::Ring& ring) {
				 return geometry::pointInPolygon(rounded, ring) != geometry::PointInPolygon::Outside;
			};
			if (isIn(floor->ringMillimeters) && std::ranges::none_of(floor->holesMillimeters, isIn)) {
				return 0.0F;
			}
			const glm::dvec2 exact = frame.metersExact(point) * 1000.0;
			nearest = std::min(nearest, millimetersToOutline(exact, floor->ringMillimeters));
			for (const geometry::Ring& hole : floor->holesMillimeters) {
				nearest = std::min(nearest, millimetersToOutline(exact, hole));
			}
		}
		for (const WallSegment* wall : walls) {
			const world::Frame& frame = drawn->structureFrame(wall->structure);
			if (frame.reaches(point)) {
				const double toLine = millimetersToEdge(
					frame.metersExact(point) * 1000.0, drawn->getVertex(wall->v0)->millimeters, drawn->getVertex(wall->v1)->millimeters
				);
				nearest = std::min(nearest, std::max(0.0, toLine - static_cast<double>(halfThicknessMm(*wall))));
			}
		}
		float meters = static_cast<float>(nearest / 1000.0);
		for (const ecs::PlacedItemIndex::Entry* item : waiting) {
			meters = std::min(meters, ecs::metersFromItem(*item, point));
		}
		return meters;
	}

} // namespace construction
