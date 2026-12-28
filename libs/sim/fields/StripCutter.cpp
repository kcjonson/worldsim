#include "StripCutter.h"

#include "FieldStore.h"
#include "WorkedGround.h"

#include <boolean/RingBoolean.h>
#include <core/IntegerDivision.h>
#include <globe/StructureJoin.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <optional>
#include <utility>

namespace fields {

	using geometry::RegionPolygon;
	using geometry::Ring;
	using geometry::Vec2i64;

	namespace {

		struct Rectangle {
			Vec2i64 low;
			Vec2i64 high;

			[[nodiscard]] Ring ring() const { return {low, {high.x, low.y}, high, {low.x, high.y}}; }

			[[nodiscard]] bool allBeyondOneSide(const Vec2i64& first, const Vec2i64& second, const Vec2i64& third) const {
				return std::max({first.x, second.x, third.x}) < low.x || std::min({first.x, second.x, third.x}) > high.x ||
					   std::max({first.y, second.y, third.y}) < low.y || std::min({first.y, second.y, third.y}) > high.y;
			}
		};

		// Without the corners that lie, with both their neighbours, beyond one side of the rectangle: taking such a corner out
		// moves no edge that comes into it.
		Ring withoutFarCorners(const Ring& ring, const Rectangle& near) {
			Ring kept;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const Vec2i64& before = kept.empty() ? ring.back() : kept.back();
				const Vec2i64& after = corner + 1 < ring.size() ? ring[corner + 1] : (kept.empty() ? ring.back() : kept.front());
				if (!near.allBeyondOneSide(before, ring[corner], after)) {
					kept.push_back(ring[corner]);
				}
			}
			return kept;
		}

		// Whether a patch can lie on a field's ground: each is within a structure's reach of its frame's origin.
		bool canMeet(const world::Frame& frame, const world::Frame& other) {
			constexpr double kSpareMeters = 10.0; // what the flat ground stretches by that far out
			const auto		 origin = other.origin();
			return frame.reaches(origin) &&
				   glm::length(frame.metersExact(origin)) <= 2.0 * geometry::globe::kStructureReachMeters + kSpareMeters;
		}

		IndexRange rangeOver(std::int64_t low, std::int64_t high, std::int64_t length) {
			return {
				.first = static_cast<std::int32_t>(geometry::floorDiv(low, length)),
				.end = static_cast<std::int32_t>(geometry::floorDiv(high - 1, length) + 1),
			};
		}

	} // namespace

	StripCutter::StripCutter(const Field& ofField, const WorkedGround& ground, const StripSize& stripSize)
		: field(ofField.entity),
		  rows(axesOf(ofField)),
		  size(stripSize) {
		const RowAxes drawnIn{.frame = ofField.frame, .origin = {}, .rowMillidegrees = 0};
		RegionPolygon drawn = movedToRows(drawnIn, rows, ofField.ring).value();
		const auto	  outlineBox = boxOf(drawn.outer);
		outline.push_back({.ring = std::move(drawn.outer), .box = outlineBox});
		for (const GroundPatch& patch : ground.patches()) {
			if (!canMeet(rows.frame, patch.rows.frame)) {
				continue;
			}
			for (const RegionPolygon& polygon : patch.ground) {
				std::optional<RegionPolygon> moved = movedToRows(patch.rows, rows, polygon);
				if (!moved || !boxOf(moved->outer).meets(outlineBox)) {
					continue;
				}
				const auto box = boxOf(moved->outer);
				worked.push_back({.ring = std::move(moved->outer), .box = box});
				for (Ring& hole : moved->holes) {
					const auto holeBox = boxOf(hole);
					worked.push_back({.ring = std::move(hole), .box = holeBox});
				}
			}
		}
	}

	IndexRange StripCutter::bands() const {
		const geometry::TreeBox& box = outline.front().box;
		return rangeOver(static_cast<std::int64_t>(box.lowY), static_cast<std::int64_t>(box.highY), size.widthMm);
	}

	IndexRange StripCutter::segments(std::int32_t band) const {
		const std::int64_t near = band * size.widthMm;
		const std::int64_t far = near + size.widthMm;
		std::int64_t	   low = std::numeric_limits<std::int64_t>::max();
		std::int64_t	   high = std::numeric_limits<std::int64_t>::min();
		for (const BoxedRing& boxed : outline) {
			for (std::size_t corner = 0; corner < boxed.ring.size(); ++corner) {
				const Vec2i64& start = boxed.ring[corner];
				const Vec2i64& end = boxed.ring[(corner + 1) % boxed.ring.size()];
				if (std::max(start.y, end.y) < near || std::min(start.y, end.y) > far) {
					continue;
				}
				for (const Vec2i64& each : {start, end}) {
					// Where the edge comes into the band, a millimetre out for the rounding.
					const std::int64_t line = std::clamp(each.y, near, far);
					const double	   along = line == each.y
											 ? 0.0
											 : static_cast<double>(end.x - start.x) * static_cast<double>(line - each.y) /
												   static_cast<double>(end.y - start.y);
					const std::int64_t at = each.x + geometry::roundHalfUp(along);
					low = std::min(low, at - 1);
					high = std::max(high, at + 1);
				}
			}
		}
		return low < high ? rangeOver(low, high, size.lengthMm) : IndexRange{};
	}

	std::vector<RegionPolygon> StripCutter::open(const StripKey& key) const {
		if (key.field != field || key.rowMillidegrees != rows.rowMillidegrees) {
			return {};
		}
		const Vec2i64	low{key.segment * size.lengthMm, key.band * size.widthMm};
		const Rectangle strip{.low = low, .high = low + Vec2i64{size.lengthMm, size.widthMm}};
		const auto		stripBox = boxOf(strip.ring());
		const auto		near = [&](const std::vector<BoxedRing>& rings) {
			 std::vector<Ring> found;
			 for (const BoxedRing& boxed : rings) {
				 if (boxed.box.meets(stripBox)) {
					 found.push_back(withoutFarCorners(boxed.ring, strip));
				 }
			 }
			 return found;
		};
		const std::vector<std::vector<Ring>> snapped = geometry::snapRounded({near(outline), {strip.ring()}, near(worked)});
		std::vector<RegionPolygon>			 ground = geometry::regionOfFills({snapped[0], snapped[1]}, {snapped[2]});
		std::erase_if(ground, [](const RegionPolygon& piece) { return tooSmallToWork(piece); });
		return ground;
	}

	std::vector<RegionPolygon> groundBetween(const std::vector<RegionPolygon>& open, std::int64_t from, std::int64_t to) {
		if (std::abs(to - from) < kLeastWorkedMm) {
			return {};
		}
		std::vector<Ring> rings;
		std::int64_t	  stop = to;
		std::int64_t	  nearest = kLeastWorkedMm + 1;
		std::int64_t	  low = std::numeric_limits<std::int64_t>::max();
		std::int64_t	  high = std::numeric_limits<std::int64_t>::min();
		for (const RegionPolygon& polygon : open) {
			for (const Ring& ring : geometry::RegionRings(polygon)) {
				rings.push_back(ring);
				for (const Vec2i64& corner : ring) {
					const std::int64_t gap = std::abs(corner.x - to);
					if (gap < nearest || (gap == nearest && corner.x < stop)) {
						nearest = gap;
						stop = corner.x;
					}
					low = std::min(low, corner.y);
					high = std::max(high, corner.y);
				}
			}
		}
		if (rings.empty() || std::abs(stop - from) < kLeastWorkedMm) {
			return {};
		}
		const Rectangle						 between{.low = {std::min(from, stop), low}, .high = {std::max(from, stop), high}};
		const std::vector<std::vector<Ring>> snapped = geometry::snapRounded({std::move(rings), {between.ring()}});
		return geometry::regionOfFills(snapped, {});
	}

} // namespace fields
