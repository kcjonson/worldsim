#include "DrawnAreas.h"

#include "ConstructionWorld.h"
#include "StructureFrame.h"

#include <core/Vec2i64.h>
#include <fields/FieldStore.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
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

		struct TouchBox {
			geometry::Vec2i64 low;
			geometry::Vec2i64 high;

			[[nodiscard]] bool holds(const geometry::Vec2i64& point) const {
				return point.x >= low.x - kFoundationTouchToleranceMm && point.x <= high.x + kFoundationTouchToleranceMm &&
					   point.y >= low.y - kFoundationTouchToleranceMm && point.y <= high.y + kFoundationTouchToleranceMm;
			}
			void add(const geometry::Vec2i64& point) {
				low = {std::min(low.x, point.x), std::min(low.y, point.y)};
				high = {std::max(high.x, point.x), std::max(high.y, point.y)};
			}
		};

		// Whether a corner of one ring is on an edge of another. The boxes keep a thousand corners against a thousand edges cheap.
		bool anyCornerTouches(const geometry::Ring& corners, const geometry::Ring& edges) {
			TouchBox whole{.low = edges.front(), .high = edges.front()};
			for (const geometry::Vec2i64& point : edges) {
				whole.add(point);
			}
			geometry::Ring close;
			std::ranges::copy_if(corners, std::back_inserter(close), [&whole](const geometry::Vec2i64& corner) {
				return whole.holds(corner);
			});
			if (close.empty()) {
				return false;
			}
			for (std::size_t index = 0; index < edges.size(); ++index) {
				const geometry::Vec2i64& start = edges[index];
				const geometry::Vec2i64& end = edges[(index + 1) % edges.size()];
				TouchBox				 edge{.low = start, .high = start};
				edge.add(end);
				const bool isTouched = std::ranges::any_of(close, [&](const geometry::Vec2i64& corner) {
					return edge.holds(corner) && geometry::withinDistanceOfSegment(corner, start, end, kFoundationTouchToleranceMm);
				});
				if (isTouched) {
					return true;
				}
			}
			return false;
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

	std::string DrawnAreas::touchRefusal(const world::Frame& frame, const geometry::Ring& ring) const {
		if (ring.empty()) {
			return {};
		}
		const auto meets = [&ring](const geometry::Ring& other) {
			return anyCornerTouches(ring, other) || anyCornerTouches(other, ring);
		};
		for (const DrawnArea* area : areasNear(frame.point(ring.front()), reachMetersOf(ring))) {
			const std::optional<geometry::RegionPolygon> held = movedToFrame(*area->frame, frame, area->rings);
			if (held && (meets(held->outer) || std::ranges::any_of(held->holes, meets))) {
				return "overlaps " + area->name;
			}
		}
		return {};
	}

} // namespace construction
