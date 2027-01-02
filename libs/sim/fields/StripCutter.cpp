#include "StripCutter.h"

#include "FieldStore.h"
#include "WorkedGround.h"

#include <boolean/RingBoolean.h>
#include <core/IntegerDivision.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iterator>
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

		Rectangle areaOf(const StripKey& key, const StripSize& size) {
			const Vec2i64 low{key.segment * size.lengthMm, key.band * size.widthMm};
			return {.low = low, .high = low + Vec2i64{size.lengthMm, size.widthMm}};
		}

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

		// Those of `rings`, each with its box, that come near the rectangle.
		template <typename BoxedRings>
		void addNear(const BoxedRings& rings, const Rectangle& area, std::vector<Ring>& into) {
			const geometry::TreeBox areaBox = boxOf(area.ring());
			for (const auto& boxed : rings) {
				if (boxed.box.meets(areaBox)) {
					into.push_back(withoutFarCorners(boxed.ring, area));
				}
			}
		}

		std::vector<Ring> ringsOf(const geometry::RegionRings& ground) {
			return {ground.begin(), ground.end()};
		}

		// Adds what of `part` is in `piece`. All of it, where only the rounding along their edges is beyond; less when more
		// was opened beside the piece after it was cut, which the two are now one part with.
		void addWithin(RegionPolygon part, const RegionPolygon& piece, std::vector<RegionPolygon>& into) {
			const std::vector<std::vector<Ring>> snapped = geometry::snapRounded({ringsOf(part), ringsOf(piece)});
			std::vector<RegionPolygon>			 shared =
				geometry::regionOfFills({snapped[0], snapped[1]}, {}, geometry::FillRule::NonZero, geometry::OutlineDetail::Exact);
			const std::vector<RegionPolygon> beyond =
				geometry::regionOfFills({snapped[0]}, {snapped[1]}, geometry::FillRule::NonZero, geometry::OutlineDetail::Exact);
			const auto isSmall = [](const RegionPolygon& each) { return tooSmallToWork(each); };
			double	   sharedSquareMeters = 0.0;
			for (const RegionPolygon& each : shared) {
				sharedSquareMeters += geometry::regionAreaSquareMeters(each);
			}
			if (sharedSquareMeters > 0.5 * geometry::regionAreaSquareMeters(part) && std::ranges::all_of(beyond, isSmall)) {
				into.push_back(std::move(part));
				return;
			}
			simplifyWorked(shared);
			std::erase_if(shared, isSmall);
			std::ranges::move(shared, std::back_inserter(into));
		}

		bool isClosed(std::uint64_t closed, std::int64_t halfMetre) {
			return (closed >> static_cast<std::uint64_t>(halfMetre) & 1U) != 0;
		}

		IndexRange rangeOver(std::int64_t low, std::int64_t high, std::int64_t length) {
			return {
				.first = static_cast<std::int32_t>(geometry::floorDiv(low, length)),
				.end = static_cast<std::int32_t>(geometry::floorDiv(high - 1, length) + 1),
			};
		}

	} // namespace

	StripCutter::StripCutter(const Field& ofField, const WorkedGround& ground, const StripSizes& stripSizes)
		: StripCutter(
			  ofField.entity,
			  axesOf(ofField),
			  movedToRows({.frame = ofField.frame, .origin = {}, .rowMillidegrees = 0}, axesOf(ofField), ofField.ring).value().outer,
			  stripSizes,
			  std::nullopt
		  ) {
		keepWorked(ground, outline.front().box);
	}

	StripCutter::StripCutter(const Field& ofField, const WorkedGround& ground, std::size_t ofPatch, const StripSize& size)
		: StripCutter(
			  ofField.entity,
			  ground.patches()[ofPatch].rows,
			  movedToRows({.frame = ofField.frame, .origin = {}, .rowMillidegrees = 0}, ground.patches()[ofPatch].rows, ofField.ring)
				  .value()
				  .outer,
			  size,
			  ofPatch
		  ) {
		keepWorked(ground, outline.front().box);
	}

	StripCutter::StripCutter(const Stretch& stretch, const WorkedGround& ground)
		: StripCutter(
			  stretch.strip.field,
			  stretch.rows,
			  stretch.outline,
			  stretch.size,
			  stretch.strip.work == StripWork::Reap ? std::optional<std::size_t>(stretch.strip.patch) : std::nullopt
		  ) {
		keepWorked(ground, boxOf(areaOf(stretch.strip, stretch.size).ring()));
	}

	StripCutter::StripCutter(
		ecs::EntityID			   ofField,
		const RowAxes&			   ofRows,
		Ring					   outlineInRows,
		const StripSizes&		   stripSizes,
		std::optional<std::size_t> ofPatch
	)
		: field(ofField),
		  rows(ofRows),
		  sizes(stripSizes),
		  patch(ofPatch) {
		const auto outlineBox = boxOf(outlineInRows);
		outline.push_back({.ring = std::move(outlineInRows), .box = outlineBox});
	}

	void StripCutter::keepWorked(const WorkedGround& ground, const geometry::TreeBox& about) {
		for (std::size_t index = 0; index < ground.patches().size(); ++index) {
			const GroundPatch& each = ground.patches()[index];
			const bool		   isOther = patch.has_value() && each.use.state != GroundState::Worked && index != *patch;
			if (isOther || each.ground.empty() || !canMeet(rows.frame, each.rows.frame)) {
				continue;
			}
			std::vector<BoxedRing>& ofState = each.use.state == GroundState::Sown	  ? sown
											  : each.use.state == GroundState::Tilled ? tilled
																					  : reaped;
			const auto				keep = [&about, &into = ofState](const Ring& ring) {
				 if (const geometry::TreeBox box = boxOf(ring); box.meets(about)) {
					into.push_back({.ring = ring, .box = box});
				}
			};
			for (const RegionPolygon& polygon : each.ground) {
				std::optional<RegionPolygon> moved;
				if (each.rows != rows) {
					moved = movedToRows(each.rows, rows, polygon);
					if (!moved) {
						continue;
					}
				}
				const RegionPolygon& inRows = moved ? *moved : polygon;
				keep(inRows.outer);
				std::ranges::for_each(inRows.holes, keep);
			}
		}
	}

	IndexRange StripCutter::bands(StripWork work) const {
		const geometry::TreeBox& box = outline.front().box;
		return rangeOver(static_cast<std::int64_t>(box.lowY), static_cast<std::int64_t>(box.highY), sizes.of(work).widthMm);
	}

	IndexRange StripCutter::segments(std::int32_t band, StripWork work) const {
		const StripSize&   size = sizes.of(work);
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

	std::vector<StripKey> StripCutter::keysTouching(const geometry::TreeBox& box, StripWork work) const {
		const StripSize& size = sizes.of(work);
		const auto over = [](double low, double high, std::int64_t length) {
			const auto first = std::llround(low);
			return rangeOver(first, std::max(std::llround(high), first + 1), length);
		};
		const IndexRange	  across = over(box.lowY, box.highY, size.widthMm);
		const IndexRange	  along = over(box.lowX, box.highX, size.lengthMm);
		const IndexRange	  all = bands(work);
		std::vector<StripKey> keys;
		for (std::int32_t band = std::max(across.first, all.first); band < std::min(across.end, all.end); ++band) {
			const IndexRange there = segments(band, work);
			for (std::int32_t segment = std::max(along.first, there.first); segment < std::min(along.end, there.end); ++segment) {
				keys.push_back({
					.field = field,
					.rowMillidegrees = rows.rowMillidegrees,
					.band = band,
					.segment = segmentNumber(segment),
					.work = work,
					.patch = static_cast<std::uint32_t>(patch.value_or(0)),
				});
			}
		}
		return keys;
	}

	std::vector<ClosedStrip>
	closedBy(ecs::EntityID field, std::int32_t rowMillidegrees, const StripSize& size, const Ring& outline, StripWork work) {
		const geometry::TreeBox	 box = boxOf(outline);
		const auto				 lowX = std::llround(box.lowX);
		const auto				 highX = std::max(std::llround(box.highX), lowX + 1);
		const auto				 lowY = std::llround(box.lowY);
		const IndexRange		 across = rangeOver(lowY, std::max(std::llround(box.highY), lowY + 1), size.widthMm);
		const IndexRange		 along = rangeOver(lowX, highX, size.lengthMm);
		std::vector<ClosedStrip> strips;
		struct Reach {
			double low = 0.0;
			double high = 0.0;
		};
		std::vector<Reach> edges; // what each edge covers along the row while it is in the band
		for (std::int32_t band = across.first; band < across.end; ++band) {
			const std::int64_t near = band * size.widthMm;
			const std::int64_t far = near + size.widthMm;
			edges.clear();
			for (std::size_t corner = 0; corner < outline.size(); ++corner) {
				const Vec2i64& start = outline[corner];
				const Vec2i64& end = outline[(corner + 1) % outline.size()];
				if (outline.size() > 1 && (std::max(start.y, end.y) <= near || std::min(start.y, end.y) >= far)) {
					continue;
				}
				const auto alongAt = [&](const Vec2i64& each) {
					const std::int64_t line = std::clamp(each.y, near, far);
					return line == each.y ? static_cast<double>(each.x)
										  : static_cast<double>(each.x) + static_cast<double>(end.x - start.x) *
																			  static_cast<double>(line - each.y) /
																			  static_cast<double>(end.y - start.y);
				};
				const double first = alongAt(start);
				const double second = alongAt(end);
				edges.push_back({.low = std::min(first, second), .high = std::max(first, second)});
			}
			for (std::int32_t segment = along.first; segment < along.end; ++segment) {
				const std::int64_t start = segment * size.lengthMm;
				const std::int64_t stop = start + size.lengthMm;
				std::uint64_t	   closed = 0;
				for (std::int64_t low = start; low < stop; low += kHalfMetreMm) {
					const std::int64_t high = std::min(low + kHalfMetreMm, stop);
					if (high <= lowX || low >= highX) {
						continue;
					}
					// With no edge in it, all of it is under the outline or none is.
					const bool isPoint = outline.size() == 1;
					const bool isUnder =
						isPoint ||
						std::ranges::any_of(
							edges, [&](const Reach& edge) { return edge.high > static_cast<double>(low) && edge.low < static_cast<double>(high); }
						) ||
						geometry::pointInPolygon({low + (high - low) / 2, near + size.widthMm / 2}, outline) == geometry::PointInPolygon::Inside;
					if (isUnder) {
						closed |= std::uint64_t{1} << static_cast<std::uint64_t>((low - start) / kHalfMetreMm);
					}
				}
				if (closed != 0) {
					strips.push_back(
						{.key =
							 {.field = field,
							  .rowMillidegrees = rowMillidegrees,
							  .band = band,
							  .segment = segmentNumber(segment),
							  .work = work},
						 .halfMetres = closed}
					);
				}
			}
		}
		return strips;
	}

	bool StripCutter::isWorkedAt(const Vec2i64& point, StripWork work) const {
		const geometry::TreeBox at = boxOf({point});
		// No two polygons share ground, so a point in a hole, or on an island in one, tells by how many rings it is in.
		const auto isRound = [&](const BoxedRing& boxed) {
			return boxed.box.meets(at) && geometry::pointInPolygon(point, boxed.ring) == geometry::PointInPolygon::Inside;
		};
		if (work == StripWork::Reap) {
			return std::ranges::count_if(reaped, isRound) % 2 != 0;
		}
		const auto ofTilled = work == StripWork::Till ? std::ranges::count_if(tilled, isRound) : 0;
		return (ofTilled + std::ranges::count_if(sown, isRound)) % 2 != 0;
	}

	bool StripCutter::mayHaveTilled(const StripKey& key) const {
		const geometry::TreeBox area = boxOf(areaOf(key, sizes.of(key.work)).ring());
		return std::ranges::any_of(tilled, [&area](const BoxedRing& boxed) { return boxed.box.meets(area); });
	}

	double StripCutter::squareMetersReaped(const RegionPolygon& piece) const {
		const geometry::TreeBox box = boxOf(piece.outer);
		std::vector<Ring>		near;
		addNear(
			reaped,
			{.low = {std::llround(box.lowX), std::llround(box.lowY)}, .high = {std::llround(box.highX), std::llround(box.highY)}},
			near
		);
		if (near.empty()) {
			return 0.0;
		}
		const std::vector<std::vector<Ring>> snapped = geometry::snapRounded({std::move(near), ringsOf(piece)});
		double								 squareMeters = 0.0;
		for (const RegionPolygon& each :
			 geometry::regionOfFills({snapped[0], snapped[1]}, {}, geometry::FillRule::NonZero, geometry::OutlineDetail::Exact)) {
			squareMeters += geometry::regionAreaSquareMeters(each);
		}
		return squareMeters;
	}

	Ring StripCutter::outlineAbout(const StripKey& key) const {
		return withoutFarCorners(outline.front().ring, areaOf(key, sizes.of(key.work)));
	}

	std::vector<RegionPolygon> StripCutter::open(const StripKey& key, std::uint64_t closed) const {
		const bool isOfPatch = key.work != StripWork::Reap || patch == std::optional<std::size_t>(key.patch);
		if (key.field != field || key.rowMillidegrees != rows.rowMillidegrees || !isOfPatch) {
			return {};
		}
		const StripSize&		   size = sizes.of(key.work);
		const Vec2i64			   low{key.segment * size.lengthMm, key.band * size.widthMm};
		const std::int64_t		   halfMetres = geometry::ceilDiv(size.lengthMm, kHalfMetreMm);
		std::vector<RegionPolygon> ground;
		for (std::int64_t first = 0; first < halfMetres; ++first) {
			if (isClosed(closed, first)) {
				continue;
			}
			std::int64_t end = first + 1;
			while (end < halfMetres && !isClosed(closed, end)) {
				++end;
			}
			std::ranges::move(
				openIn(
					key.work,
					low + Vec2i64{first * kHalfMetreMm, 0},
					low + Vec2i64{std::min(end * kHalfMetreMm, size.lengthMm), size.widthMm}
				),
				std::back_inserter(ground)
			);
			first = end;
		}
		std::erase_if(ground, [](const RegionPolygon& piece) { return tooSmallToWork(piece); });
		return ground;
	}

	std::vector<RegionPolygon> StripCutter::groundOf(const StripKey& key, GroundState state) const {
		assert(state != GroundState::Worked && "it is open, and not kept");
		if (key.field != field || key.rowMillidegrees != rows.rowMillidegrees) {
			return {};
		}
		const Rectangle			   area = areaOf(key, sizes.of(key.work));
		std::vector<RegionPolygon> ground = groundIn(state == GroundState::Sown ? sown : tilled, area.low, area.high);
		std::erase_if(ground, [](const RegionPolygon& piece) { return tooSmallToWork(piece); });
		return ground;
	}

	std::vector<RegionPolygon>
	StripCutter::groundIn(const std::vector<BoxedRing>& rings, const Vec2i64& low, const Vec2i64& high) const {
		const Rectangle	  area{.low = low, .high = high};
		std::vector<Ring> ofState;
		addNear(rings, area, ofState);
		if (ofState.empty()) {
			return {};
		}
		std::vector<Ring> ofField;
		addNear(outline, area, ofField);
		const std::vector<std::vector<Ring>> snapped = geometry::snapRounded({std::move(ofField), {area.ring()}, std::move(ofState)});
		std::vector<RegionPolygon>			 ground =
			geometry::regionOfFills({snapped[0], snapped[1], snapped[2]}, {}, geometry::FillRule::NonZero, geometry::OutlineDetail::Exact);
		simplifyWorked(ground);
		return ground;
	}

	std::vector<RegionPolygon> StripCutter::openIn(StripWork work, const Vec2i64& low, const Vec2i64& high) const {
		if (work == StripWork::Sow) {
			return groundIn(tilled, low, high);
		}
		if (work == StripWork::Reap) {
			return groundIn(sown, low, high);
		}
		const Rectangle	  area{.low = low, .high = high};
		std::vector<Ring> ofField;
		std::vector<Ring> closed;
		addNear(outline, area, ofField);
		addNear(tilled, area, closed);
		addNear(sown, area, closed);
		const std::vector<std::vector<Ring>> snapped = geometry::snapRounded({std::move(ofField), {area.ring()}, std::move(closed)});
		std::vector<RegionPolygon>			 ground =
			geometry::regionOfFills({snapped[0], snapped[1]}, {snapped[2]}, geometry::FillRule::NonZero, geometry::OutlineDetail::Exact);
		simplifyWorked(ground);
		return ground;
	}

	std::vector<RegionPolygon>
	StripCutter::openBetween(const StripKey& key, const RegionPolygon& piece, std::int64_t from, std::int64_t to) const {
		std::int64_t stop = to;
		std::int64_t nearest = kLeastWorkedMm + 1;
		for (const Ring& ring : geometry::RegionRings(piece)) {
			for (const Vec2i64& corner : ring) {
				const std::int64_t gap = std::abs(corner.x - to);
				if (gap > kLeastWorkedMm) {
					continue;
				}
				if (gap < nearest || (gap == nearest && corner.x < stop)) {
					nearest = gap;
					stop = corner.x;
				}
			}
		}
		if (std::abs(stop - from) < kLeastWorkedMm) {
			return {};
		}
		// An end of the piece may be a rounded corner, so there the cut goes on to the next half metre, the nearest place that
		// open() can have cut it.
		const StripSize&		   size = sizes.of(key.work);
		const geometry::TreeBox	   box = boxOf(piece.outer);
		const std::int64_t		   start = key.segment * size.lengthMm;
		const std::int64_t		   lineBefore = start + geometry::floorDiv(std::llround(box.lowX) - start, kHalfMetreMm) * kHalfMetreMm;
		const std::int64_t		   lineAfter =
			std::min(start + geometry::ceilDiv(std::llround(box.highX) - start, kHalfMetreMm) * kHalfMetreMm, start + size.lengthMm);
		const std::int64_t		   near = key.band * size.widthMm;
		const auto				   between = [&](std::int64_t low, std::int64_t high) {
			std::vector<RegionPolygon> ground;
			for (RegionPolygon& part : openIn(
					 key.work,
					 {static_cast<double>(low) <= box.lowX ? lineBefore : low, near},
					 {static_cast<double>(high) >= box.highX ? lineAfter : high, near + size.widthMm}
				 )) {
				addWithin(std::move(part), piece, ground);
			}
			return ground;
		};
		std::vector<RegionPolygon> ground = between(std::min(from, stop), std::max(from, stop));
		const std::int64_t		   farEnd = std::llround(to > from ? box.highX : box.lowX);
		if (stop != farEnd) {
			// Left alone it would never be offered, and could cut off a little ground worked from the other end.
			for (RegionPolygon& rest : between(std::min(stop, farEnd), std::max(stop, farEnd))) {
				if (tooSmallToWork(rest)) {
					ground.push_back(std::move(rest));
				}
			}
		}
		return ground;
	}

} // namespace fields
