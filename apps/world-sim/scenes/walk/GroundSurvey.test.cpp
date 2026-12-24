#include "GroundSurvey.h"
#include "WalkPlanet.h"

#include <world/globe/ChunkGround.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <vector>

using namespace world_sim::walk;

namespace {

	constexpr glm::dvec2 kSize{200.0, 120.0};

	// Two grounds either side of a line, and a river across them.
	GroundSurvey country(double lineX, double riverY, double riverMeters) {
		return {kSize, [=](const glm::dvec2& at) -> std::uint8_t {
					return std::abs(at.y - riverY) < 0.5 * riverMeters ? GroundSurvey::kWater : (at.x < lineX ? 1 : 2);
				}};
	}

} // namespace

TEST(GroundSurvey, sharesAreOfTheView) {
	const GroundSurvey survey = country(10.0, 20.0, 12.0);
	const glm::dvec2   view{20.0, 10.0};

	const GroundShares dry = survey.in({-50.0, -30.0}, view);
	EXPECT_EQ(dry.edge, 0.0);
	EXPECT_EQ(dry.water, 0.0);
	EXPECT_EQ(dry.shore, 0.0);

	// A metre on either side of the line, of 20.
	const GroundShares edge = survey.in({10.0, -30.0}, view);
	EXPECT_NEAR(edge.edge, 0.1, 1e-9);
	EXPECT_EQ(edge.shore, 0.0);

	// The bank is through the middle, with two metres on either side of it.
	const GroundShares bank = survey.in({-50.0, 14.0}, view);
	EXPECT_NEAR(bank.water, 0.5, 1e-9);
	EXPECT_NEAR(bank.shore, 0.4, 1e-9);
	EXPECT_EQ(bank.edge, 0.0);

	// No edge is under water.
	EXPECT_EQ(survey.in({10.0, 20.0}, view).edge, 0.0);
	EXPECT_EQ(survey.in({10.0, 20.0}, view).water, 1.0);
}

TEST(GroundSurvey, viewsOfTwoCountriesAreFoundAlike) {
	const GroundSurvey one = country(-40.0, -25.0, 12.0);
	const GroundSurvey other = country(31.3, 25.4, 12.0);
	const glm::dvec2   view{20.0, 10.0};
	const auto		   pairs = alikeViews(one, other, view, &GroundShares::water, 3);
	ASSERT_EQ(pairs.size(), 3U);
	for (const AlikeViews& pair : pairs) {
		EXPECT_LT(pair.one.furthestFrom(pair.other), 0.02);
		EXPECT_GT(pair.other.water, 0.1);
		EXPECT_EQ(one.in(pair.oneAt, view).furthestFrom(pair.one), 0.0);
		EXPECT_EQ(other.in(pair.otherAt, view).furthestFrom(pair.other), 0.0);
	}
	EXPECT_NE(pairs[0].oneAt, pairs[1].oneAt);
}

// Over a chunk with a river past its middle.
TEST(GroundSurvey, kindsAreThoseOfTheMeshPointsAndTheRiver) {
	WalkPlanet planet = makeWalkPlanet(6'371'000.0);
	const auto tundra =
		findBorder(planet, {.latitudeDegrees = 50.0, .one = worldgen::Biome::AlpineTundra, .other = worldgen::Biome::AlpineTundra});
	ASSERT_TRUE(tundra);
	const auto name = planet.chunks->chunkAt(*tundra);
	const auto frame = planet.chunks->frame(name);
	layRiver(planet, {.middle = frame.origin(), .widthMeters = 12.0});
	const auto ground =
		world::globe::makeChunkGround({.chunks = *planet.chunks, .planet = *planet.biomes, .water = planet.water, .name = name});
	const auto chunk = worldview::globe::makeChunkPicture(
		{.chunks = *planet.chunks, .planet = *planet.biomes, .ground = ground, .neighbours = {}, .rivers = planet.rivers, .canopy = {}}
	);

	constexpr double		kNearMeters = 200.0; // well inside the chunk
	constexpr double		kMostHalfWidth = 7.5;
	std::vector<glm::dvec2> course;
	for (const auto& point : planet.rivers.front().points) {
		course.push_back(frame.toMeters(point.place));
		if (glm::length(course.back()) < kNearMeters) {
			EXPECT_EQ(kindOfGround(chunk, glm::dvec3(geometry::globe::directionOf(point.place))), GroundSurvey::kWater);
		}
	}

	constexpr std::size_t  kGrounds = world::globe::kGroundSurfaces.size();
	std::set<std::uint8_t> seen;
	int					   wrong = 0;
	int					   flooded = 0;
	for (std::int64_t row = ground.points.firstRow(); row <= ground.points.lastRow(); row += 5) {
		const auto line = planet.chunks->mesh().row(row);
		ground.points.eachIn(row, [&](std::int64_t index, double, std::size_t number) {
			const glm::dvec3   way = line.spot(index);
			const std::uint8_t kind = kindOfGround(chunk, way);
			if (kind == GroundSurvey::kWater) {
				if (index % 5 == 0) {
					const glm::dvec2 at = frame.toMeters(planet.chunks->mesh().place({.row = row, .index = index}));
					double			 nearest = std::numeric_limits<double>::max();
					for (const glm::dvec2& middle : course) {
						nearest = std::min(nearest, glm::length(at - middle));
					}
					flooded += nearest > kMostHalfWidth + 1.0 ? 1 : 0;
				}
				return;
			}
			const auto first = ground.amounts.begin() + static_cast<std::ptrdiff_t>(number * kGrounds);
			const auto here = std::max_element(first, first + static_cast<std::ptrdiff_t>(kGrounds)) - first;
			wrong += kind == here ? 0 : 1;
			seen.insert(kind);
		});
	}
	EXPECT_EQ(wrong, 0);
	EXPECT_EQ(flooded, 0);
	EXPECT_GT(seen.size(), 1U);
}
