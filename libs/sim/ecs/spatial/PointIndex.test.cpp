#include "PointIndex.h"

#include "../EntityPosition.h"
#include "../PlaceRounding.test.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <utility>
#include <vector>

using namespace ecs;

namespace {

	constexpr world::CellSize kCells = *world::CellSize::fromMillimeters(16'000);

	// On the smallest planet, about each of the test places.
	class PointIndexTest : public ::testing::TestWithParam<world::test::TestPlace> {
	  protected:
		world::WorldGrid::Scope	 grid{world::test::smallPlanet()};
		world::test::TestPoints	 at{world::test::pointAt(GetParam())};
		PointIndex				 index{kCells};

		/// Every id, nearest first from `from`, with its distance.
		std::vector<std::pair<uint64_t, float>> walk(world::WorldPoint from) const {
			std::vector<std::pair<uint64_t, float>> visited;
			index.nearestFirst(from, [&](uint64_t id, float meters) {
				visited.emplace_back(id, meters);
				return true;
			});
			return visited;
		}
	};

} // namespace

INSTANTIATE_TEST_SUITE_P(Places, PointIndexTest, ::testing::ValuesIn(world::test::kTestPlaces), ::testing::PrintToStringParamName());

// Near and far, on the other side of the planet too, well past the rings the walk widens through before it reads every
// cell, the points come nearest first and an erased one is gone.
TEST_P(PointIndexTest, WalksEveryPointNearestFirst) {
	index.insert(5, at(3.0, 4.0));
	index.insert(2, at(-2.9, -4.0));
	index.insert(9, at(0.5, 0.0));
	index.insert(7, at(40.0, -2.0));
	index.insert(1, at(-1500.0, 20.0));
	index.insert(4, at(-3594.0, 0.0));
	const geometry::globe::Place here = at(0.0, 0.0).place();
	index.insert(6, geometry::globe::Place{-here.x, -here.y, -here.z});
	index.insert(3, at(900.0, 0.0));
	ASSERT_EQ(index.size(), 8U);

	const auto visited = walk(at(0.0, 0.0));
	const std::vector<uint64_t> expected{9, 2, 5, 7, 3, 1, 4, 6};
	ASSERT_EQ(visited.size(), expected.size());
	for (std::size_t i = 0; i < expected.size(); ++i) {
		EXPECT_EQ(visited[i].first, expected[i]) << "at " << i;
	}
	EXPECT_NEAR(visited[2].second, 5.0F, test::kPlaceRoundingMeters);

	index.erase(2, at(-2.9, -4.0));
	index.erase(8, at(1.0, 1.0));
	EXPECT_EQ(index.size(), 7U);
	EXPECT_EQ(walk(at(0.0, 0.0)).front().first, 9U);
	EXPECT_EQ(walk(at(0.0, 0.0))[1].first, 5U);
}

// A visit that returns false ends the walk there, so a search reads no farther than it needs.
TEST_P(PointIndexTest, StopsWhenTheVisitSaysSo) {
	for (uint64_t id = 1; id <= 50; ++id) {
		index.insert(id, at(static_cast<double>(id) * 10.0, 0.0));
	}
	std::vector<uint64_t> visited;
	index.nearestFirst(at(0.0, 0.0), [&](uint64_t id, float) {
		visited.push_back(id);
		return visited.size() < 3;
	});
	EXPECT_EQ(visited, (std::vector<uint64_t>{1, 2, 3}));
}

// Two indexes walked together come in the order one holding both sets' points gives, however unlike in size and
// whichever is named first.
TEST_P(PointIndexTest, WalksTwoIndexesAsOne) {
	PointIndex few{kCells};
	PointIndex many{kCells};
	for (uint64_t id = 1; id <= 200; ++id) {
		const world::WorldPoint point = at(static_cast<double>(id % 20) * 9.0, static_cast<double>(id / 20) * 11.0);
		index.insert(id, point);
		(id % 50 == 0 ? few : many).insert(id, point);
	}
	for (const auto& both : {std::vector<const PointIndex*>{&few, &many}, std::vector<const PointIndex*>{&many, &few}}) {
		std::vector<std::pair<uint64_t, float>> visited;
		PointIndex::nearestFirst(both, at(60.0, 30.0), [&](uint64_t id, float meters) {
			visited.emplace_back(id, meters);
			return true;
		});
		EXPECT_EQ(visited.size(), 200U);
		EXPECT_EQ(visited, walk(at(60.0, 30.0)));
	}
}

// A few hundred points, two of them in one place and some far off, walk in the order a sorted list of every one gives,
// equal distances by id, from points in the thick of them and among the far ones.
TEST_P(PointIndexTest, WalksADenseSetInTheOrderASortedListGives) {
	std::mt19937 draws(1492);
	// `middle` give or take up to `spreadCentimeters`, to the centimetre.
	const auto around = [&](double middle, int spreadCentimeters) {
		return middle + static_cast<double>(static_cast<int>(draws() % static_cast<uint32_t>(2 * spreadCentimeters)) - spreadCentimeters) / 100.0;
	};
	const double farWest = -3584.0;
	std::vector<std::pair<uint64_t, world::WorldPoint>> points;
	for (uint64_t id = 1; id <= 300; ++id) {
		points.emplace_back(id, at(around(0.0, 20'000), around(0.0, 20'000)));
	}
	for (uint64_t id = 301; id <= 360; ++id) {
		points.emplace_back(id, at(around(farWest, 4'000), around(0.0, 4'000)));
	}
	points.emplace_back(362, at(3.0, 4.0));
	points.emplace_back(361, at(3.0, 4.0));
	for (const auto& [id, point] : points) {
		index.insert(id, point);
	}

	for (const world::WorldPoint from :
		 {at(0.0, 0.0), at(37.3, -12.1), at(farWest + 3.0, 2.0), at(farWest - 3.0, -1.0), at(150.0, 150.0)}) {
		std::vector<std::pair<float, uint64_t>> sorted;
		for (const auto& [id, point] : points) {
			sorted.emplace_back(metersApart(from, point), id);
		}
		std::ranges::sort(sorted);
		const auto visited = walk(from);
		ASSERT_EQ(visited.size(), sorted.size());
		for (std::size_t i = 0; i < sorted.size(); ++i) {
			ASSERT_EQ(visited[i].first, sorted[i].second) << "at " << i;
			ASSERT_EQ(visited[i].second, sorted[i].first) << "at " << i;
		}
	}
}

// within finds the same points as a check of every one, near the middle and far off, from a circle inside one cell to one
// wider than all of them.
TEST_P(PointIndexTest, WithinFindsWhatACheckOfEveryPointFinds) {
	std::mt19937 draws(2027);
	const auto	 around = [&](double middle, int spreadMeters) {
		  return middle + static_cast<double>(static_cast<int>(draws() % static_cast<uint32_t>(2 * spreadMeters)) - spreadMeters);
	};
	const double farWest = -3584.0;
	std::vector<std::pair<uint64_t, world::WorldPoint>> points;
	for (uint64_t id = 1; id <= 400; ++id) {
		points.emplace_back(id, at(around(0.0, 1'500), around(0.0, 1'500)));
	}
	for (uint64_t id = 401; id <= 450; ++id) {
		points.emplace_back(id, at(around(farWest, 60), around(0.0, 60)));
	}
	for (const auto& [id, point] : points) {
		index.insert(id, point);
	}

	for (const world::WorldPoint from : {at(0.0, 0.0), at(311.7, -95.2), at(farWest + 2.0, 1.0)}) {
		for (const float meters : {4.0F, 60.0F, 400.0F, 20'000.0F}) {
			std::vector<uint64_t> expected;
			for (const auto& [id, point] : points) {
				if (metersApart(from, point) <= meters) {
					expected.push_back(id);
				}
			}
			std::vector<uint64_t> found{999};
			index.within(from, meters, found);
			ASSERT_EQ(found.front(), 999U) << "appends after what is there";
			found.erase(found.begin());
			std::ranges::sort(found);
			EXPECT_EQ(found, expected) << meters << " m";
		}
	}
}
