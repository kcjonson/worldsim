#include "WorkedGround.h"

#include "StripCutter.h"

#include <boolean/RingBoolean.h>
#include <offset/WallOffset.h>
#include <polygon/Polygon.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <utility>

namespace fields {

	using geometry::RegionPolygon;
	using geometry::Ring;

	namespace {

		// Whether an edge is on a line that strips and stops are cut on, and long enough for a slit beside it to matter.
		bool isAlongACut(const geometry::Vec2i64& run) {
			return (run.x == 0 || run.y == 0) && std::max(std::abs(run.x), std::abs(run.y)) >= kLeastWorkedMm;
		}

		void simplifyWorkedRing(Ring& ring) {
			geometry::simplifyRing(ring, 0); // so that each straight run is one edge
			std::vector<std::size_t> ends;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const geometry::Vec2i64& before = ring[(corner + ring.size() - 1) % ring.size()];
				const geometry::Vec2i64& after = ring[(corner + 1) % ring.size()];
				if (isAlongACut(ring[corner] - before) || isAlongACut(after - ring[corner])) {
					ends.push_back(corner);
				}
			}
			geometry::simplifyRing(ring, geometry::kBooleanSimplifyEpsMm, ends);
		}

	} // namespace

	void simplifyWorked(std::vector<RegionPolygon>& ground) {
		const auto hasNoWidth = [](const Ring& ring) { return geometry::signedAreaDoubled(ring).sign() == 0; };
		for (RegionPolygon& polygon : ground) {
			simplifyWorkedRing(polygon.outer);
			std::ranges::for_each(polygon.holes, simplifyWorkedRing);
			std::erase_if(polygon.holes, hasNoWidth);
		}
		std::erase_if(ground, [&hasNoWidth](const RegionPolygon& polygon) { return hasNoWidth(polygon.outer); });
	}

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

	std::int64_t Stretch::reached() const {
		const std::int64_t way = std::llround(workedMm);
		return to < from ? from - way : from + way;
	}

	geometry::Vec2i64 Stretch::middleAhead() const {
		return fields::middleAhead(ground, from, to, workedMm);
	}

	geometry::Vec2i64 middleAhead(const RegionPolygon& ground, std::int64_t from, std::int64_t to, double workedMm) {
		const std::int64_t length = std::abs(to - from);
		const std::int64_t way =
			std::clamp<std::int64_t>(std::llround(workedMm) + kLeastWorkedMm, 1, std::max<std::int64_t>(length - 1, 1));
		const std::int64_t along = to < from ? from - way : from + way;
		std::vector<double> crossings;
		const auto			cross = [&crossings, along](const Ring& ring) {
			 for (std::size_t index = 0; index < ring.size(); ++index) {
				 const geometry::Vec2i64& start = ring[index];
				 const geometry::Vec2i64& end = ring[(index + 1) % ring.size()];
				 if ((start.x <= along) != (end.x <= along)) {
					 const double share = static_cast<double>(along - start.x) / static_cast<double>(end.x - start.x);
					 crossings.push_back(static_cast<double>(start.y) + share * static_cast<double>(end.y - start.y));
				 }
			 }
		};
		cross(ground.outer);
		std::ranges::for_each(ground.holes, cross);
		std::ranges::sort(crossings);
		double middle = 0.0;
		double widest = -1.0;
		for (std::size_t index = 0; index + 1 < crossings.size(); index += 2) {
			if (const double width = crossings[index + 1] - crossings[index]; width > widest) {
				widest = width;
				middle = (crossings[index] + crossings[index + 1]) / 2.0;
			}
		}
		return {along, std::llround(middle)};
	}

	const Stretch* WorkedGround::stretchOn(const StripKey& strip) const {
		const auto found = std::ranges::find(begun, strip, &Stretch::strip);
		return found != begun.end() ? &*found : nullptr;
	}

	void WorkedGround::begin(Stretch stretch) {
		assert(stretchOn(stretch.strip) == nullptr && "a strip is worked by one at a time");
		begun.push_back(std::move(stretch));
	}

	bool WorkedGround::moveOn(ecs::EntityID worker, const StripKey& strip, double millimeters) {
		const auto found = std::ranges::find(begun, strip, &Stretch::strip);
		if (found == begun.end() || found->isEnded || found->worker != worker) {
			return false;
		}
		found->workedMm = std::min(found->workedMm + millimeters, static_cast<double>(std::abs(found->to - found->from)));
		return true;
	}

	void WorkedGround::end(const StripKey& strip) {
		const auto found = std::ranges::find(begun, strip, &Stretch::strip);
		assert(found != begun.end() && "nobody began that strip");
		found->isEnded = true;
	}

	std::optional<StripKey> WorkedGround::joinEnded(const StripSize& size) {
		const auto ended = std::ranges::find_if(begun, &Stretch::isEnded);
		if (ended == begun.end()) {
			return std::nullopt;
		}
		const Stretch stretch = std::move(*ended);
		begun.erase(ended);
		const StripCutter cutter(stretch, *this, size);
		join(stretch.rows, cutter.openBetween(stretch.strip, stretch.ground, stretch.from, stretch.reached()));
		return stretch.strip;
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
			joins.push_back({.patch = static_cast<std::size_t>(std::distance(records.begin(), patch)), .box = addedBoxes.back()});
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

		std::vector<RegionPolygon> joined =
			geometry::unionOfFills(geometry::snapRounded({std::move(standing), std::move(added)}), geometry::OutlineDetail::Exact);
		simplifyWorked(joined);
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
		++patch->revision;
	}

} // namespace fields
