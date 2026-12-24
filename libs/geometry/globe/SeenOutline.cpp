#include "SeenOutline.h"

#include "../nav/SightFrontier.h"
#include "../offset/WallOffset.h"
#include "../predicates/Predicates.h"
#include "../visibility/Visibility.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace geometry::globe {

	namespace {

		// A corner this far inside a side is off it for good, once both are rounded to places and cut.
		constexpr double kClearMillimeters = 1.2;

		// A corner of the seen ground this near a side is on its edge along that side.
		constexpr std::int64_t kAlongMillimeters = 4;

		glm::dvec2 asDoubles(const Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		Vec2i64 rounded(const glm::dvec2& point) {
			return {std::llround(point.x), std::llround(point.y)};
		}

		// How far to push a side out, along `outward`, to cover the corners just outside it. The corners come by their x.
		double pushOf(
			const Vec2i64&			 from,
			const Vec2i64&			 to,
			const glm::dvec2&		 along,
			double					 length,
			const glm::dvec2&		 outward,
			std::span<const Vec2i64> corners
		) {
			constexpr double kEnds = 3.0; // the corners at a side's own ends stay
			// No corner further from the side than this moves it.
			constexpr std::int64_t kNear = kPushMillimeters + 1;
			const auto [lowY, highY] = std::minmax(from.y, to.y);
			const auto first = std::ranges::lower_bound(corners, std::min(from.x, to.x) - kNear, {}, &Vec2i64::x);
			const auto last = std::ranges::upper_bound(corners, std::max(from.x, to.x) + kNear, {}, &Vec2i64::x);
			double	   push = 0.0;
			for (const Vec2i64& corner : std::ranges::subrange(first, last)) {
				if (corner.y < lowY - kNear || corner.y > highY + kNear) {
					continue;
				}
				const glm::dvec2 offset = asDoubles(corner - from);
				const double	 at = glm::dot(offset, along);
				const double	 needed = glm::dot(offset, outward) + kClearMillimeters;
				if (at > kEnds && at < length - kEnds && needed <= static_cast<double>(kPushMillimeters)) {
					push = std::max(push, needed);
				}
			}
			return push;
		}

		// A piece in two parts, and the sides of the outline that its outer part starts and ends in the middle of.
		struct Cut {
			Ring					   outer; // along the outline
			Ring					   inner; // back again
			std::optional<std::size_t> startSide;
			std::optional<std::size_t> endSide;
		};

		Cut cutOf(const Ring& piece, const Ring& outline) {
			const std::size_t count = outline.size();
			const auto		  cornerAt = [&](const Vec2i64& point) {
				   return static_cast<std::size_t>(std::ranges::find(outline, point) - outline.begin());
			};
			// Where the piece crosses a side its corner is a millimetre short of it.
			const auto isOn = [&](const Vec2i64& point, std::size_t side) {
				return withinDistanceOfSegment(point, outline[side], outline[(side + 1) % count], 2);
			};
			Cut			cut;
			std::size_t outerCount = 1;
			if (cornerAt(piece.front()) == count) {
				if (const std::size_t next = cornerAt(piece[1]); next < count) {
					const std::size_t side = (next + count - 1) % count;
					cut.startSide = isOn(piece.front(), side) ? std::optional(side) : std::nullopt;
				} else {
					for (std::size_t side = 0; side < count && !cut.startSide; ++side) {
						if (isOn(piece.front(), side) && isOn(piece[1], side)) {
							cut.startSide = side;
							cut.endSide = side;
							outerCount = 2;
						}
					}
				}
			}
			while (outerCount < piece.size() && cornerAt(piece[outerCount]) < count) {
				++outerCount;
			}
			if (const std::size_t last = cornerAt(piece[outerCount - 1]);
				last < count && outerCount < piece.size() && isOn(piece[outerCount], last)) {
				cut.endSide = last;
				++outerCount;
			}
			cut.outer.assign(piece.begin(), piece.begin() + static_cast<std::ptrdiff_t>(outerCount));
			cut.inner.assign(piece.begin() + static_cast<std::ptrdiff_t>(outerCount), piece.end());
			return cut;
		}

	} // namespace

	Ring straightened(const Ring& outline, std::span<const Vec2i64> corners) {
		Ring straight = outline;
		simplifyRing(straight, kStraightenMillimeters);
		if (!simpleAround(straight, {0, 0})) {
			straight = outline;
		}
		std::vector<Vec2i64> byX(corners.begin(), corners.end());
		std::ranges::sort(byX, {}, &Vec2i64::x);
		struct Side {
			glm::dvec2 outward;
			double	   push = 0.0;
		};
		const std::size_t count = straight.size();
		std::vector<Side> sides;
		sides.reserve(count);
		for (std::size_t side = 0; side < count; ++side) {
			const glm::dvec2 way = asDoubles(straight[(side + 1) % count] - straight[side]);
			const double	 length = std::sqrt(glm::dot(way, way));
			const glm::dvec2 along = way / length;
			const glm::dvec2 outward{along.y, -along.x};
			sides.push_back({outward, pushOf(straight[side], straight[(side + 1) % count], along, length, outward, byX)});
		}
		Ring pushed = straight;
		for (std::size_t corner = 0; corner < count; ++corner) {
			const Side& before = sides[(corner + count - 1) % count];
			const Side& after = sides[corner];
			if (before.push == 0.0 && after.push == 0.0) {
				continue;
			}
			// To where the two pushed sides meet, unless they are so nearly in line that it is far off.
			constexpr double kLeastTurn = 0.3;
			const double	 turn = before.outward.x * after.outward.y - before.outward.y * after.outward.x;
			glm::dvec2		 move = std::max(before.push, after.push) * (before.push < after.push ? after.outward : before.outward);
			if (std::abs(turn) >= kLeastTurn) {
				move =
					glm::dvec2{
						before.push * after.outward.y - after.push * before.outward.y,
						after.push * before.outward.x - before.push * after.outward.x
					} /
					turn;
			}
			pushed[corner] = pushed[corner] + rounded(move);
		}
		return simpleAround(pushed, {0, 0}) ? pushed : straight;
	}

	void runOnAlongSides(std::vector<Ring>& pieces, const Ring& outline, std::span<const Vec2i64> corners) {
		const auto goesAlong = [&](const Vec2i64& from, const Vec2i64& to) {
			return std::ranges::any_of(corners, [&](const Vec2i64& corner) {
				return withinDistanceOfSegment(corner, from, to, kAlongMillimeters);
			});
		};
		// As far back inside the seen ground as the rest of the piece's inner side.
		const auto inward = [](const Vec2i64& corner) {
			const glm::dvec2 way = asDoubles(corner);
			const double	 length = std::sqrt(glm::dot(way, way));
			return rounded(way * std::max(0.0, 1.0 - static_cast<double>(nav::kSeenPieceOverlapMm) / length));
		};

		std::vector<Cut> cuts;
		for (const Ring& piece : pieces) {
			Cut cut = cutOf(piece, outline);
			if (!cuts.empty() && cut.startSide && cut.startSide == cuts.back().endSide &&
				goesAlong(cuts.back().outer.back(), cut.outer.front())) {
				Cut& before = cuts.back();
				before.outer.pop_back();
				before.outer.insert(before.outer.end(), cut.outer.begin() + 1, cut.outer.end());
				before.inner.insert(before.inner.begin(), cut.inner.begin(), cut.inner.end());
				before.endSide = cut.endSide;
			} else {
				cuts.push_back(std::move(cut));
			}
		}
		std::vector<Ring> longer;
		for (Cut& cut : cuts) {
			if (cut.endSide) {
				if (const Vec2i64& end = outline[(*cut.endSide + 1) % outline.size()]; goesAlong(cut.outer.back(), end)) {
					cut.outer.back() = end;
					cut.inner.insert(cut.inner.begin(), inward(end));
				}
			}
			if (cut.startSide) {
				if (const Vec2i64& start = outline[*cut.startSide]; goesAlong(start, cut.outer.front())) {
					cut.outer.front() = start;
					cut.inner.push_back(inward(start));
				}
			}
			Ring& ring = longer.emplace_back(std::move(cut.outer));
			ring.insert(ring.end(), cut.inner.begin(), cut.inner.end());
			if (!isSimple(ring).pass) {
				return;
			}
		}
		pieces = std::move(longer);
	}

} // namespace geometry::globe
