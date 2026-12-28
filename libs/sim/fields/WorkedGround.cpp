#include "WorkedGround.h"

#include <boolean/RingBoolean.h>
#include <polygon/Polygon.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace fields {

	using geometry::RegionPolygon;
	using geometry::Ring;

	bool tooSmallToWork(const geometry::RegionRings& ground) {
		constexpr double kLeastAreaSquareMm = 10'000.0;
		geometry::Int128 doubledArea(0);
		double			 perimeter = 0.0;
		for (const Ring& ring : ground) {
			doubledArea = doubledArea + geometry::signedAreaDoubled(ring);
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const geometry::Vec2i64 run = ring[(corner + 1) % ring.size()] - ring[corner];
				perimeter += std::sqrt(geometry::dot(run, run).toDouble());
			}
		}
		const double doubled = std::abs(doubledArea.toDouble()); // a hole by itself winds the other way
		return doubled < 2.0 * kLeastAreaSquareMm || doubled < static_cast<double>(kLeastWorkedMm) * perimeter;
	}

	geometry::TreeBox boxOf(const Ring& ring) {
		const auto [west, east] = std::ranges::minmax(ring, {}, &geometry::Vec2i64::x);
		const auto [north, south] = std::ranges::minmax(ring, {}, &geometry::Vec2i64::y);
		return {
			.lowX = static_cast<double>(west.x),
			.lowY = static_cast<double>(north.y),
			.highX = static_cast<double>(east.x),
			.highY = static_cast<double>(south.y),
		};
	}

	void WorkedGround::join(const RowAxes& rows, const std::vector<RegionPolygon>& ground) {
		if (ground.empty()) {
			return;
		}
		auto patch = std::ranges::find(records, rows, &GroundPatch::rows);
		if (patch == records.end()) {
			records.push_back({.rows = rows, .ground = {}});
			patch = std::prev(records.end());
		}

		std::vector<geometry::TreeBox> addedBoxes;
		std::vector<Ring>			   added;
		for (const RegionPolygon& polygon : ground) {
			addedBoxes.push_back(boxOf(polygon.outer));
			added.push_back(polygon.outer);
			added.insert(added.end(), polygon.holes.begin(), polygon.holes.end());
		}
		// A ring clear of the new ground stays as it is. A hole of a polygon that isn't clear goes back into whichever holds
		// it afterwards.
		const auto isMet = [&addedBoxes](const Ring& ring) {
			return std::ranges::any_of(addedBoxes, [box = boxOf(ring)](const geometry::TreeBox& other) { return box.meets(other); });
		};
		std::vector<Ring>		   standing;
		std::vector<Ring>		   clearHoles;
		std::vector<RegionPolygon> clear;
		for (RegionPolygon& polygon : patch->ground) {
			if (!isMet(polygon.outer)) {
				clear.push_back(std::move(polygon));
				continue;
			}
			standing.push_back(std::move(polygon.outer));
			for (Ring& hole : polygon.holes) {
				(isMet(hole) ? standing : clearHoles).push_back(std::move(hole));
			}
		}

		std::vector<RegionPolygon> joined = geometry::unionOfFills(geometry::snapRounded({std::move(standing), std::move(added)}));
		for (RegionPolygon& polygon : joined) {
			std::erase_if(polygon.holes, [](const Ring& hole) { return tooSmallToWork(hole); });
		}
		for (Ring& hole : clearHoles) {
			RegionPolygon* holder = nullptr;
			for (RegionPolygon& polygon : joined) {
				// A corner of the hole may be on the outline, but never all of them.
				const bool holds = std::ranges::any_of(hole, [&polygon](const geometry::Vec2i64& corner) {
					return geometry::pointInPolygon(corner, polygon.outer) == geometry::PointInPolygon::Inside;
				});
				if (holds &&
					(holder == nullptr || geometry::signedAreaDoubled(polygon.outer) < geometry::signedAreaDoubled(holder->outer))) {
					holder = &polygon;
				}
			}
			if (holder != nullptr) {
				holder->holes.push_back(std::move(hole));
			}
		}
		std::ranges::move(clear, std::back_inserter(joined));
		patch->ground = std::move(joined);
	}

} // namespace fields
