#include "world/coordinates/WorldGrid.h"

#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldPointTestSupport.h"
#include "world/globe/GroundChunks.h"

#include <worldgen/data/PhysicalConstants.h>

#include <gtest/gtest.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>
#include <set>
#include <vector>

using namespace world;

namespace {

	constexpr CellSize kCell = CellSize::fromMillimeters(8'000).value();

	bool holds(const std::vector<ChunkCoordinate>& chunks, ChunkCoordinate chunk) {
		return std::ranges::find(chunks, chunk) != chunks.end();
	}

	class WorldGridAt : public ::testing::TestWithParam<test::TestPlace> {
	  protected:
		// Places all over a disc round the point.
		std::vector<WorldPoint> spotsWithin(double meters, int count) const {
			std::mt19937						   random(7);
			std::uniform_real_distribution<double> share(0.0, 1.0);
			std::vector<WorldPoint>				   out;
			for (int i = 0; i < count; ++i) {
				const double away = meters * std::sqrt(share(random));
				const double way = 2.0 * std::numbers::pi * share(random);
				out.push_back(at(away * std::cos(way), away * std::sin(way)));
			}
			return out;
		}

		WorldGrid::Scope	   grid{test::earth()};
		const test::TestPoints at{test::pointAt(GetParam())};
	};

	INSTANTIATE_TEST_SUITE_P(Places, WorldGridAt, ::testing::ValuesIn(test::kTestPlaces), [](const auto& place) { return place.param.name; });

} // namespace

TEST(WorldGridTest, RefusesARadiusOutsideTheRange) {
	EXPECT_FALSE(WorldGrid::planet(0.099 * worldgen::kEarthRadiusMeters).has_value());
	EXPECT_FALSE(WorldGrid::planet(10.01 * worldgen::kEarthRadiusMeters).has_value());
	EXPECT_FALSE(WorldGrid::planet(std::nan("")).has_value());
	EXPECT_TRUE(WorldGrid::planet(0.1 * worldgen::kEarthRadiusMeters).has_value());
	EXPECT_TRUE(WorldGrid::planet(10.0 * worldgen::kEarthRadiusMeters).has_value());
}

TEST(WorldGridTest, InstallsForItsLifetime) {
	const WorldGrid beneath = WorldGrid::active();
	{
		const WorldGrid::Scope outer(test::earth());
		EXPECT_EQ(WorldGrid::active(), test::earth());
		{
			const WorldGrid::Scope inner(test::smallPlanet());
			EXPECT_EQ(WorldGrid::active(), test::smallPlanet());
		}
		EXPECT_EQ(WorldGrid::active(), test::earth());
	}
	EXPECT_EQ(WorldGrid::active(), beneath) << "the test program's own is active again";
}

TEST_P(WorldGridAt, AChunkIsFoundByItsBandAndNumber) {
	const ChunkCoordinate chunk = at.origin.chunk();
	EXPECT_EQ(WorldGrid::active().chunkNamed(chunk.band, chunk.number), chunk);
	EXPECT_FALSE(WorldGrid::active().chunkNamed(chunk.band, WorldGrid::active().chunks().chunksIn(chunk.band)).has_value());
	EXPECT_FALSE(WorldGrid::active().chunkNamed(chunk.band, -1).has_value());
	EXPECT_FALSE(WorldGrid::active().chunkNamed(WorldGrid::active().chunks().lastBand() + 1, 0).has_value());
	EXPECT_FALSE(WorldGrid::active().chunkNamed(WorldGrid::active().chunks().firstBand() - 1, 0).has_value());
}

TEST_P(WorldGridAt, NeighborsNameEachOther) {
	const ChunkCoordinate			   chunk = at.origin.chunk();
	const std::vector<ChunkCoordinate> beside = WorldGrid::active().neighbors(chunk);
	EXPECT_GE(beside.size(), 3U);
	EXPECT_FALSE(holds(beside, chunk));
	for (const ChunkCoordinate& other : beside) {
		EXPECT_TRUE(holds(WorldGrid::active().neighbors(other), chunk)) << chunkText(other);
	}
}

TEST_P(WorldGridAt, ChunksNearAreThoseTheCircleReaches) {
	for (const float radius : {0.0F, 40.0F, 300.0F, 900.0F}) {
		std::vector<ChunkCoordinate> near{ChunkCoordinate{.band = 1, .number = 1}};
		WorldGrid::active().chunksNear(at.origin, radius, near);
		EXPECT_TRUE(std::ranges::is_sorted(near));
		EXPECT_EQ(std::set(near.begin(), near.end()).size(), near.size());
		for (const WorldPoint& spot : spotsWithin(radius, 400)) {
			ASSERT_TRUE(holds(near, spot.chunk())) << radius << " m misses " << chunkText(spot.chunk());
		}
		// No more than the circle and a ring of chunks round it would hold.
		const double across = 2.0 * radius / 512.0 + 2.0;
		EXPECT_LE(static_cast<double>(near.size()), across * across + 3.0) << radius;
	}
}

TEST_P(WorldGridAt, ChunksCoveringHoldAllOfARingAndABox) {
	const PointRing					   triangle{at(-700.0, 400.0), at(700.0, 400.0), at(0.0, -800.0)};
	const std::vector<ChunkCoordinate> ringed = WorldGrid::active().chunksCovering(triangle);
	const std::vector<ChunkCoordinate> boxed = WorldGrid::active().chunksCovering(at.origin, glm::dvec2(900.0, 1300.0));
	for (int i = 0; i <= 40; ++i) {
		for (int j = 0; j <= 40; ++j) {
			const double across = i / 40.0;
			const double down = j / 40.0;
			ASSERT_TRUE(holds(ringed, at((across - 0.5) * 1400.0 * down, -800.0 + 1200.0 * down).chunk()));
			ASSERT_TRUE(holds(boxed, at(900.0 * across, 1300.0 * down).chunk()));
		}
	}
	EXPECT_TRUE(WorldGrid::active().chunksCovering(PointRing{}).empty());
}

TEST_P(WorldGridAt, AChunksOutlineRunsRoundItsMiddle) {
	const ChunkCoordinate chunk = at.origin.chunk();
	const Frame			  frame(chunk);
	const PointRing		  outline = WorldGrid::active().outline(chunk);
	double				  turned = 0.0;
	double				  farthest = 0.0;
	for (std::size_t i = 0; i < outline.size(); ++i) {
		const glm::dvec2 from = frame.metersExact(outline[i]);
		const glm::dvec2 to = frame.metersExact(outline[(i + 1) % outline.size()]);
		turned += std::atan2(from.x * to.y - from.y * to.x, glm::dot(from, to));
		farthest = std::max(farthest, glm::length(from));
	}
	EXPECT_NEAR(std::abs(turned), 2.0 * std::numbers::pi, 1e-6);
	EXPECT_GT(farthest, 250.0);
	EXPECT_LT(farthest, 700.0);
}

TEST_P(WorldGridAt, PiecesCoverTheChunkAndShareNoGround) {
	const ChunkCoordinate		  chunk = at.origin.chunk();
	const std::vector<ChunkPiece> pieces = WorldGrid::active().pieces(chunk, 64.0);
	double						  area = 0.0;
	for (const ChunkPiece& piece : pieces) {
		area += piece.squareMeters();
		for (const glm::dvec2 share : {glm::dvec2(0.0), glm::dvec2(1.0, 0.0), glm::dvec2(0.5), glm::dvec2(1.0)}) {
			ASSERT_EQ(piece.at(share.x, share.y).chunk(), chunk);
		}
		ASSERT_EQ(piece.inChunkBy(0.5, 0.5, glm::dvec2(400.0, -400.0)).chunk(), chunk) << "stopped by the edge";
	}
	const Frame		frame(chunk);
	const PointRing outline = WorldGrid::active().outline(chunk);
	double			ringed = 0.0;
	for (std::size_t i = 0; i < outline.size(); ++i) {
		const glm::dvec2 from = frame.metersExact(outline[i]);
		const glm::dvec2 to = frame.metersExact(outline[(i + 1) % outline.size()]);
		ringed += 0.5 * (from.x * to.y - from.y * to.x);
	}
	EXPECT_NEAR(area / std::abs(ringed), 1.0, 0.01);
}

TEST_P(WorldGridAt, ABoxIsTakenIntoTheAxesOfAChunkItRunsInto) {
	const glm::vec2 size(12.0F, 5.0F);
	const Frame		box = Frame::at(at.origin);
	for (const ChunkCoordinate& chunk : test::chunksAround(at.origin.chunk(), 1)) {
		const BoxInChunk inChunk = WorldGrid::active().boxInChunk(chunk, at.origin, size);
		const Frame		 frame(chunk);
		for (const glm::dvec2 inside : {glm::dvec2(0.01), glm::dvec2(11.99, 0.01), glm::dvec2(6.0, 2.5), glm::dvec2(11.99, 4.99)}) {
			const glm::dvec2 spot = frame.metersExact(box.point(inside));
			EXPECT_TRUE(inChunk.holds(spot));
			EXPECT_TRUE(glm::all(glm::greaterThanEqual(spot, inChunk.low)) && glm::all(glm::lessThanEqual(spot, inChunk.high)));
		}
		for (const glm::dvec2 outside : {glm::dvec2(-0.01, 2.0), glm::dvec2(12.01, 2.0), glm::dvec2(6.0, 5.01), glm::dvec2(6.0, -0.01)}) {
			EXPECT_FALSE(inChunk.holds(frame.metersExact(box.point(outside))));
		}
	}
}

TEST_P(WorldGridAt, ACellHasItsPlacesAndIsAsFarAsItsNearestSpot) {
	const WorldCell	 cell = WorldGrid::active().cell(at.origin, kCell);
	const WorldPoint middle = WorldGrid::active().cellCenter(cell, kCell);
	EXPECT_LE(distanceMeters(middle, at.origin), WorldGrid::metersFromCellCenter(kCell));
	EXPECT_EQ(WorldGrid::active().metersToCell(at.origin, cell, kCell), 0.0F);
	for (const WorldPoint& spot : spotsWithin(60.0, 400)) {
		const WorldCell other = WorldGrid::active().cell(spot, kCell);
		EXPECT_LE(WorldGrid::active().metersToCell(at.origin, other, kCell), distanceMeters(at.origin, spot) + 0.002);
		EXPECT_LE(distanceMeters(spot, WorldGrid::active().cellCenter(other, kCell)), WorldGrid::metersFromCellCenter(kCell));
	}
}

TEST_P(WorldGridAt, CellsNearHoldEveryCellTheCircleReaches) {
	std::vector<WorldCell> near;
	WorldGrid::active().cellsNear(at.origin, 50.0F, kCell, near);
	const std::set<WorldCell> named(near.begin(), near.end());
	EXPECT_EQ(named.size(), near.size());
	for (const WorldPoint& spot : spotsWithin(50.0, 2000)) {
		ASSERT_TRUE(named.contains(WorldGrid::active().cell(spot, kCell)));
	}
	for (const WorldCell& cell : near) {
		ASSERT_LE(WorldGrid::active().metersToCell(at.origin, cell, kCell), 50.0F);
	}
	// A cube's slanted cut through the ground crosses up to three cells where flat squares have one.
	EXPECT_LT(static_cast<double>(near.size()) * 64.0, 4.0 * std::numbers::pi * 58.0 * 58.0);
}

TEST_P(WorldGridAt, CellsBetweenTwoCirclesAreThoseTheNarrowerMisses) {
	std::vector<WorldCell> narrow;
	std::vector<WorldCell> wide;
	std::vector<WorldCell> between;
	WorldGrid::active().cellsNear(at.origin, 20.0F, kCell, narrow);
	WorldGrid::active().cellsNear(at.origin, 50.0F, kCell, wide);
	WorldGrid::active().cellsBetween(at.origin, 20.0F, 50.0F, kCell, between);
	std::set<WorldCell> both(narrow.begin(), narrow.end());
	for (const WorldCell& cell : between) {
		EXPECT_TRUE(both.insert(cell).second) << "in both";
	}
	EXPECT_EQ(both, std::set(wide.begin(), wide.end()));
}

// Circle by circle outward, each cell comes in the ring its distance names, one that only touches a circle included: at
// latitude and longitude 0 the point is on the corner of four cells, and every circle here ends on their edges.
TEST_P(WorldGridAt, RingsOutwardHoldEveryCellOnce) {
	std::set<WorldCell>	   found;
	std::vector<WorldCell> ring;
	const auto			   spots = spotsWithin(128.0, 4000);
	for (float narrower = -1.0F, wide = 4.0F; wide <= 128.0F; narrower = wide, wide *= 2.0F) {
		SCOPED_TRACE(wide);
		WorldGrid::active().cellsBetween(at.origin, narrower, wide, kCell, ring);
		for (const WorldCell& cell : ring) {
			ASSERT_TRUE(found.insert(cell).second) << "in two rings";
		}
		for (const WorldPoint& spot : spots) {
			const WorldCell cell = WorldGrid::active().cell(spot, kCell);
			const float		meters = WorldGrid::active().metersToCell(at.origin, cell, kCell);
			ASSERT_EQ(found.contains(cell), meters <= wide) << meters;
		}
	}
	std::vector<WorldCell> whole;
	WorldGrid::active().cellsNear(at.origin, 128.0F, kCell, whole);
	const std::set<WorldCell> wholeCells(whole.begin(), whole.end());
	// The rest of the whole circle it only nearly reaches: no ground within it is in them.
	EXPECT_TRUE(std::ranges::includes(wholeCells, found));
}

TEST_P(WorldGridAt, CellsCoveringABoxHoldAllOfIt) {
	const std::vector<WorldCell> cells = WorldGrid::active().cellsCovering(at.origin, glm::dvec2(30.0, 7.0), kCell);
	const std::set<WorldCell>	 named(cells.begin(), cells.end());
	EXPECT_EQ(named.size(), cells.size());
	for (double east = 0.0; east <= 30.0; east += 0.5) {
		for (double south = 0.0; south <= 7.0; south += 0.5) {
			ASSERT_TRUE(named.contains(WorldGrid::active().cell(at(east, south), kCell)));
		}
	}
}

TEST_P(WorldGridAt, ACellsNumberInItsChunkIsItsOwn) {
	constexpr CellSize		kSmall = CellSize::fromMillimeters(64).value();
	std::set<std::uint32_t> numbers;
	const WorldPoint		middle = WorldPoint::fromMiddle(at.origin.chunk());
	for (int i = 0; i < 40; ++i) {
		for (int j = 0; j < 40; ++j) {
			const glm::dvec2 meters((i + 0.5) * 0.064 - 1.28, (j + 0.5) * 0.064 - 1.28);
			numbers.insert(WorldGrid::active().cellInChunk(middle + meters, kSmall));
		}
	}
	EXPECT_EQ(numbers.size(), 1600U);
}

TEST(WorldCellTest, ANameForWhatIsNoPlaceIsNoPlacesCell) {
	const WorldGrid::Scope grid{test::earth()};
	const WorldCell		   place = WorldGrid::active().cell(test::origin(), kCell);
	EXPECT_EQ(WorldCell::placeless(12).placelessNumber(), 12U);
	EXPECT_FALSE(place.placelessNumber().has_value());
	EXPECT_NE(WorldCell::placeless(0), WorldCell{});
	EXPECT_FALSE(CellSize::fromMillimeters(0).has_value());
	EXPECT_FALSE(CellSize::fromMillimeters(-8).has_value());
}
