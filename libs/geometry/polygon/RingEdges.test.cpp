#include "RingEdges.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>

namespace {

	using geometry::Ring;
	using geometry::RingEdges;
	using geometry::Vec2i64;

	bool touchesAnEdge(const Ring& ring, const Vec2i64& start, const Vec2i64& end) {
		for (std::size_t edge = 0; edge < ring.size(); ++edge) {
			if (geometry::intersectSegments(start, end, ring[edge], ring[(edge + 1) % ring.size()]).relation !=
				geometry::SegmentRelation::Disjoint) {
				return true;
			}
		}
		return false;
	}

	// A comb with slanted and level edges, as passes of a brush leave, and rings of too few corners or corners in a row, asked
	// at every place round them so that corners, edges, and rays through corners all come up.
	TEST(RingEdges, AnswersAsAllTheEdgesWould) {
		Ring comb{{0, 0}, {0, -3}, {42, -3}, {42, 0}};
		for (std::int64_t tooth = 6; tooth >= 0; --tooth) {
			const std::int64_t left = tooth * 6;
			comb.insert(comb.end(), {{left + 5, 1}, {left + 4, 9 + tooth % 3}, {left + 2, 9 + tooth % 3}, {left + 1, 1}});
		}
		const Ring comesBack(comb.rbegin(), comb.rend());
		for (const Ring& ring : {comb, comesBack, Ring{{3, 1}}, Ring{{3, 1}, {9, 4}}, Ring{{2, 2}, {5, 2}, {9, 2}, {9, 8}, {9, 8}, {2, 5}}}) {
			const RingEdges edges(ring);
			for (std::int64_t x = -2; x <= 44; ++x) {
				for (std::int64_t y = -5; y <= 13; ++y) {
					const Vec2i64 at{x, y};
					ASSERT_EQ(edges.locate(at), geometry::pointInPolygon(at, ring)) << x << ", " << y;
					for (const Vec2i64& run : {Vec2i64{0, 0}, Vec2i64{1, 0}, Vec2i64{0, -2}, Vec2i64{5, 3}, Vec2i64{-17, 2}}) {
						ASSERT_EQ(edges.touchedBy(at, at + run), touchesAnEdge(ring, at, at + run))
							<< x << ", " << y << " by " << run.x << ", " << run.y;
					}
				}
			}
		}
	}

} // namespace
