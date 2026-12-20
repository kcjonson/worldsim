#include "nav/BoxGrid.h"

#include <gtest/gtest.h>

#include "core/IntegerDivision.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace geometry::nav {
	namespace {

		constexpr std::int64_t kPeriod = std::int64_t{4} << 20;

		struct HeldBox {
			std::int32_t id;
			Vec2i64		 lo;
			Vec2i64		 hi;
		};

		// Boxes near the period's end whose high x passes it, one near zero, one in the middle.
		const std::vector<HeldBox> kBoxes{
			{1, {kPeriod - 100, 0}, {kPeriod + 50, 40}},
			{2, {10, 0}, {60, 40}},
			{3, {kPeriod / 2, 0}, {kPeriod / 2 + 30, 40}},
			{4, {kPeriod - 5000, -2000}, {kPeriod + 3000, 2000}},
		};

		BoxGrid gridOf(const std::vector<HeldBox>& boxes) {
			BoxGrid grid;
			grid.period = kPeriod;
			for (const HeldBox& box : boxes) {
				grid.insert(box.id, box.lo, box.hi);
			}
			return grid;
		}

		std::vector<std::int32_t> clipped(const BoxGrid& grid, const Vec2i64& lo, const Vec2i64& hi, std::int64_t scale) {
			std::vector<std::int32_t> ids;
			grid.forEachInBox(lo, hi, scale, [&](std::int32_t id) { ids.push_back(id); });
			std::sort(ids.begin(), ids.end());
			return ids;
		}

		// The walk before copies were clipped: the query moved into the first period and
		// read at it and a period either side, each copy whole.
		std::vector<std::int32_t> unclipped(const BoxGrid& grid, const Vec2i64& lo, const Vec2i64& hi, std::int64_t scale) {
			std::vector<std::int32_t> ids;
			auto					  visit = [&](std::int32_t id) { ids.push_back(id); };
			const std::int64_t		  span	= kPeriod * scale;
			const std::int64_t		  shift = floorDiv(lo.x, span) * span;
			for (const std::int64_t copy : {-span, std::int64_t{0}, span}) {
				grid.forEachInBoxPlane({lo.x - shift + copy, lo.y}, {hi.x - shift + copy, hi.y}, scale, visit);
			}
			std::sort(ids.begin(), ids.end());
			return ids;
		}

		struct Query {
			Vec2i64					  lo;
			Vec2i64					  hi;
			std::vector<std::int32_t> expected; // ids met, each once
		};

		const std::vector<Query> kQueries{
			// Reaches the boxes astride the period's end only through the copy a period on.
			{{20, 10}, {40, 30}, {1, 2, 4}},
			// Given a period early, the same.
			{{20 - kPeriod, 10}, {40 - kPeriod, 30}, {1, 2, 4}},
			// Just short of the period's end: the copy a period back reaches the box near zero.
			{{kPeriod - 30, 10}, {kPeriod + 15, 30}, {1, 2, 4}},
			// Past the period's end, given unreduced.
			{{2 * kPeriod + 2900, 10}, {2 * kPeriod + 2950, 30}, {4}},
			{{kPeriod / 2 + 5, 5}, {kPeriod / 2 + 6, 6}, {3}},
			{{kPeriod / 4, 0}, {kPeriod / 4 + 10, 10}, {}},
		};

		std::vector<std::int32_t> once(std::vector<std::int32_t> ids) {
			ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
			return ids;
		}

		TEST(BoxGrid, ClippedCopiesMeetWhatTheWholeCopiesMeet) {
			const BoxGrid grid = gridOf(kBoxes);
			for (const std::int64_t scale : {std::int64_t{1}, std::int64_t{3}}) {
				for (const Query& q : kQueries) {
					const Vec2i64 lo = q.lo * scale;
					const Vec2i64 hi = q.hi * scale;
					const std::vector<std::int32_t> expected = unclipped(grid, lo, hi, scale);
					EXPECT_EQ(once(expected), q.expected) << "scale " << scale << " query x " << q.lo.x;
					EXPECT_EQ(clipped(grid, lo, hi, scale), expected) << "scale " << scale << " query x " << q.lo.x;
				}
			}
		}

		TEST(BoxGrid, AnEraseLeavesTheHeldHighWhereItWas) {
			std::vector<HeldBox> boxes = kBoxes;
			boxes.push_back({5, {kPeriod - 10, 0}, {kPeriod + 60000, 40}});
			BoxGrid grid = gridOf(boxes);
			grid.erase(5, boxes.back().lo, boxes.back().hi);
			for (const Query& q : kQueries) {
				const std::vector<std::int32_t> expected = unclipped(grid, q.lo, q.hi, 1);
				EXPECT_EQ(once(expected), q.expected) << "query x " << q.lo.x;
				EXPECT_EQ(clipped(grid, q.lo, q.hi, 1), expected) << "query x " << q.lo.x;
			}
			// Within the erased box's reach past the period's end, where nothing is held now.
			EXPECT_TRUE(clipped(grid, {50000, 10}, {50100, 30}, 1).empty());
			EXPECT_TRUE(unclipped(grid, {50000, 10}, {50100, 30}, 1).empty());
		}

		TEST(BoxGrid, APointNearZeroFindsTheBoxesAstrideThePeriodsEnd) {
			const BoxGrid grid = gridOf(kBoxes);
			for (const std::int64_t scale : {std::int64_t{1}, std::int64_t{3}}) {
				for (const Vec2i64 point : {Vec2i64{20, 20}, Vec2i64{20 - kPeriod, 20}, Vec2i64{kPeriod - 50, 20}, Vec2i64{2900, 0}}) {
					std::vector<std::int32_t> found;
					grid.forEachAtPoint(point * scale, scale, [&](std::int32_t id) {
						found.push_back(id);
						return false;
					});
					std::sort(found.begin(), found.end());
					std::vector<std::int32_t> holding;
					const std::int64_t		  x = point.x - floorDiv(point.x, kPeriod) * kPeriod;
					for (const HeldBox& box : kBoxes) {
						for (const std::int64_t copy : {std::int64_t{0}, kPeriod}) {
							if (box.lo.x <= x + copy && x + copy <= box.hi.x && box.lo.y <= point.y && point.y <= box.hi.y) {
								holding.push_back(box.id);
							}
						}
					}
					std::sort(holding.begin(), holding.end());
					EXPECT_EQ(found, holding) << "scale " << scale << " point x " << point.x;
				}
			}
		}

	} // namespace
} // namespace geometry::nav
