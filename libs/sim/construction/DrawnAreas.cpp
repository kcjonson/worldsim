#include "DrawnAreas.h"

#include "ConstructionWorld.h"
#include "StructureFrame.h"

#include <core/Vec2i64.h>
#include <fields/FieldStore.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace construction {

	namespace {

		// How far the ground between two places and a length in a flat frame may be apart, over a structure's reach, and more.
		constexpr double kFlatSlackMeters = 1.0;

		// How far a ring goes from its first corner.
		double reachMetersOf(const geometry::Ring& ring) {
			double farthest = 0.0;
			for (const geometry::Vec2i64& corner : ring) {
				const geometry::Vec2i64 away = corner - ring.front();
				farthest = std::max(farthest, std::sqrt(geometry::dot(away, away).toDouble()));
			}
			return farthest / static_cast<double>(geometry::kMillimetersPerMeter);
		}

		// And how far its box can, whichever way the frame it is boxed in is turned.
		double boxReachMetersOf(const geometry::Ring& ring) {
			return reachMetersOf(ring) * std::numbers::sqrt2;
		}

	} // namespace

	std::uint64_t DrawnAreas::version() const {
		return construction.version() + fieldStore.version();
	}

	const std::vector<DrawnAreas::Listed>& DrawnAreas::listed() const {
		const std::pair now(construction.version(), fieldStore.version());
		if (listedAt == now) {
			return list;
		}
		list.clear();
		for (const Foundation& foundation : construction.foundations()) {
			list.push_back(
				{.area =
					 {.kind = AreaKind::Foundation,
					  .id = foundation.id,
					  .name = "a foundation",
					  .frame = &construction.structureFrame(foundation.structure),
					  .rings = foundation.region()},
				 .corner = foundation.ring.front(),
				 .reachMeters = boxReachMetersOf(foundation.ringMillimeters)}
			);
		}
		for (const fields::Field& field : fieldStore.all()) {
			list.push_back(
				{.area = {.kind = AreaKind::Field, .id = field.id, .name = field.name, .frame = &field.frame, .rings = field.ring},
				 .corner = field.outline.front(),
				 .reachMeters = boxReachMetersOf(field.ring)}
			);
		}
		listedAt = now;
		return list;
	}

	std::vector<const DrawnArea*> DrawnAreas::areasNear(const world::WorldPoint& at, double reachMeters) const {
		std::vector<const DrawnArea*> found;
		for (const Listed& one : listed()) {
			if (world::distanceMeters(at, one.corner) <= reachMeters + one.reachMeters + kFlatSlackMeters) {
				found.push_back(&one.area);
			}
		}
		return found;
	}

	const DrawnArea*
	DrawnAreas::conflictWith(const world::Frame& frame, const geometry::RegionRings& region, std::optional<AreaKind> ignoring) const {
		if (region.outer().empty()) {
			return nullptr;
		}
		for (const DrawnArea* area : areasNear(frame.point(region.outer().front()), reachMetersOf(region.outer()))) {
			if (area->kind == ignoring) {
				continue;
			}
			const std::optional<geometry::RegionPolygon> held = movedToFrame(*area->frame, frame, area->rings);
			if (held && gapBetweenBoxes(region.outer(), held->outer) == 0 && sharesGround(region, *held)) {
				return area;
			}
		}
		return nullptr;
	}

	std::string
	DrawnAreas::overlapRefusal(const world::Frame& frame, const geometry::RegionRings& region, std::optional<AreaKind> ignoring) const {
		const DrawnArea* area = conflictWith(frame, region, ignoring);
		return area != nullptr ? "overlaps " + area->name : std::string();
	}

} // namespace construction
