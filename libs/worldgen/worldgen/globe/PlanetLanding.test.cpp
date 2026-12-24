#include "PlanetLanding.h"
#include "PlanetWater.test.h"

#include "worldgen/sampling/MainSheet.test.h"

#include <gtest/gtest.h>

#include <limits>
#include <set>
#include <stop_token>
#include <string>
#include <utility>

using namespace worldgen;
using namespace worldgen::globe;
using namespace worldgen::globe::testing;
using geometry::globe::Frame;
using geometry::globe::GroundPatch;
using geometry::globe::placeToward;

namespace {

	BiomeProvisionTable provisions() {
		BiomeProvisionTable out{};
		out[static_cast<std::size_t>(Biome::TemperateGrassland)] = {
			.foodSourcesPerSquareKilometer = 300.0F, .woodSourcesPerSquareKilometer = 300.0F
		};
		return out;
	}

	Place middlePlace(const PlanetWater& water, TileId tile) {
		return placeToward(water.planet(), middleOf(water.world(), tile));
	}

	TileId tileOf(const PlanetWater& water, const Place& place) {
		const glm::dvec3 direction = unitToward(place);
		return water.world().grid->fromUnitVector({direction.x, direction.y, direction.z});
	}

	// From a place to the nearest bank there is, by the river's own patches.
	double metersToRiver(const PlanetWater& water, const Place& place) {
		const Frame		frame(water.planet(), place);
		const WaterNear rivers = water.riversAround({.middle = unitToward(place), .reachMeters = 100.0});
		double			nearest = std::numeric_limits<double>::max();
		for (const auto* patches : {&rivers.deep, &rivers.waded}) {
			for (const GroundPatch& patch : *patches) {
				const auto& loop = patch.loops.front();
				for (std::size_t i = 0; i < loop.size(); ++i) {
					const glm::dvec2 from = frame.toMeters(loop[i]);
					const glm::dvec2 along = frame.toMeters(loop[(i + 1) % loop.size()]) - from;
					const double	 share = std::clamp(-glm::dot(from, along) / std::max(glm::dot(along, along), 1.0e-12), 0.0, 1.0);
					nearest = std::min(nearest, glm::length(from + along * share));
				}
			}
		}
		return nearest;
	}

	// To the nearest ground of a lake's tile, along rays.
	double metersToLake(const PlanetWater& water, const Place& place) {
		const Frame frame(water.planet(), place);
		double		nearest = std::numeric_limits<double>::max();
		for (int ray = 0; ray < 180; ++ray) {
			const double angle = 2.0 * std::numbers::pi * ray / 180.0;
			for (double meters = 0.5; meters < 100.0; meters += 0.5) {
				const TileId tile = tileOf(water, frame.toPlace(glm::dvec2(std::cos(angle), std::sin(angle)) * meters));
				if ((water.world().data.flags[tile] & kFlagLake) != 0) {
					nearest = std::min(nearest, meters);
					break;
				}
			}
		}
		return nearest;
	}

	void expectThirtyMeters(double meters) {
		EXPECT_NEAR(meters, kLandingWaterDistanceMeters, kLandingWaterDistanceToleranceMeters + 0.1);
	}

	void expectSame(const Landing& actual, const Landing& expected) {
		EXPECT_EQ(actual.origin, expected.origin);
		EXPECT_EQ(actual.tile, expected.tile);
		EXPECT_EQ(actual.feature, expected.feature);
		EXPECT_EQ(actual.drop.place, expected.drop.place);
		EXPECT_EQ(actual.drop.waterDistanceMeters, expected.drop.waterDistanceMeters);
	}

} // namespace

class PlanetLandingEverywhere : public ::testing::TestWithParam<double> {};
INSTANTIATE_TEST_SUITE_P(Earths, PlanetLandingEverywhere, ::testing::Values(0.1, 1.0, 10.0));

TEST_P(PlanetLandingEverywhere, ComesDownThirtyMetersFromItsRiver) {
	const PlanetWater	  water(makeCrossings(GetParam() * kEarthMeters, 400.0F));
	const GeneratedWorld& world = water.world();
	int					  checked = 0;
	std::set<int>		  latitudes;
	for (TileId tile = 0; tile < world.grid->tileCount(); ++tile) {
		if (!isRiver(world, tile) || (tile % 7 != 0 && tile != world.grid->northPole())) {
			continue;
		}
		const Landing landing = resolveLanding(water, provisions(), middlePlace(water, tile));
		ASSERT_TRUE(landing.drop.clear) << tile;
		EXPECT_EQ(landing.tile, tile);
		EXPECT_EQ(landing.feature, FreshWaterFeature::River);
		expectThirtyMeters(metersToRiver(water, landing.drop.place));
		EXPECT_NEAR(metersToRiver(water, landing.drop.place), static_cast<double>(landing.drop.waterDistanceMeters), 0.1);
		EXPECT_LE(groundDistanceMeters(water.planet(), landing.origin, landing.drop.place), kSpawnSearchRadiusMeters * std::numbers::sqrt2);
		double latitude = 0.0;
		double longitude = 0.0;
		world.grid->latLonOf(tile, latitude, longitude);
		latitudes.insert(static_cast<int>(latitude / 10.0));
		++checked;
	}
	EXPECT_GT(checked, 10);
	EXPECT_TRUE(latitudes.contains(0) && latitudes.contains(4) && latitudes.contains(6) && latitudes.contains(8) && latitudes.contains(9));
}

// On the river's way where it is 51 km from the pole.
TEST_P(PlanetLandingEverywhere, ComesDownBesideARiverNearThePole) {
	const PlanetWater	  water(makeCrossings(GetParam() * kEarthMeters, 400.0F));
	const GeneratedWorld& world = water.world();
	const glm::dvec3	  pole = middleOf(world, world.grid->northPole());
	const RiverLine*	  line = nullptr;
	const double		  turn = 51'000.0 / world.derived.planetRadiusMeters;
	const WaterNear		  rivers = water.riversAround({.middle = pole, .reachMeters = 51'000.0});
	for (const RiverLine& river : rivers.rivers) {
		if (river.kind == RiverKind::River && glm::dot(unitToward(river.points.back().place), pole) < std::cos(turn * 0.99)) {
			line = &river;
		}
	}
	ASSERT_NE(line, nullptr);
	const Place			end = line->points.back().place;
	const WatersideDrop drop = findWatersideDrop(water, end);
	EXPECT_EQ(drop.water, SpawnWater::River);
	EXPECT_TRUE(drop.clear);
	expectThirtyMeters(metersToRiver(water, drop.place));
}

TEST(PlanetLanding, APickByARiverGoesToItAndStaysThere) {
	const PlanetWater	  water(makeCrossings(kEarthMeters, 400.0F));
	const GeneratedWorld& world = water.world();
	int					  checked = 0;
	for (TileId tile = 0; tile < world.grid->tileCount(); ++tile) {
		std::array<TileId, 6> around{};
		const std::uint32_t	  count = world.grid->neighbors(tile, around);
		const bool isBeside = std::any_of(around.begin(), around.begin() + count, [&](TileId other) { return isRiver(world, other); });
		if (isRiver(world, tile) || !isBeside || tile % 17 != 0) {
			continue;
		}
		const Landing landing = resolveLanding(water, provisions(), middlePlace(water, tile));
		EXPECT_TRUE(isRiver(world, landing.tile));
		EXPECT_TRUE(landing.recommended());
		expectSame(resolveLanding(water, provisions(), landing.origin), landing);
		++checked;
	}
	EXPECT_GT(checked, 5);
}

TEST(PlanetLanding, ComesDownThirtyMetersFromALakeAtEveryLatitude) {
	const auto			world = makeGrassland(kEarthMeters, 24);
	std::vector<TileId> lakes;
	for (const auto& [latitude, longitude] :
		 {std::pair(0.0, 20.0), std::pair(45.0, 180.0), std::pair(-60.0, 70.0), std::pair(80.0, -90.0), std::pair(-90.0, 0.0)}) {
		lakes.push_back(world->grid->fromLatLon(latitude, longitude));
		test_support::addLake(*world, lakes.back());
	}
	const PlanetWater water(world);
	for (const TileId lake : lakes) {
		std::array<TileId, 6> around{};
		world->grid->neighbors(lake, around);
		const Landing landing = resolveLanding(water, provisions(), middlePlace(water, around[0]));
		EXPECT_EQ(landing.tile, around[0]);
		EXPECT_EQ(landing.feature, FreshWaterFeature::Lake);
		EXPECT_EQ(landing.drop.water, SpawnWater::Lake);
		EXPECT_TRUE(landing.drop.clear);
		expectThirtyMeters(metersToLake(water, landing.drop.place));
		expectSame(resolveLanding(water, provisions(), landing.origin), landing);
	}
}

TEST(PlanetLanding, ADryPickStaysWhereItIs) {
	const PlanetWater water(makeGrassland(kEarthMeters, 16));
	const Place		  pick = placeToward(water.planet(), toward(61.0, 12.0));
	const Landing	  landing = resolveLanding(water, provisions(), pick);
	EXPECT_EQ(landing.origin, pick);
	EXPECT_EQ(landing.drop.place, pick);
	EXPECT_EQ(landing.drop.water, SpawnWater::None);
	EXPECT_FALSE(landing.drop.clear);
	EXPECT_EQ(landing.feature, FreshWaterFeature::None);
	EXPECT_EQ(landing.assessment.water, WaterClass::RainFed);
	EXPECT_FALSE(landing.recommended());
}

// Where a river comes to a lake, with both in reach.
TEST(PlanetLanding, ARiverComesBeforeANearerLake) {
	const auto		  world = makeSmallTiles();
	const PlanetWater water(world);
	int				  both = 0;
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		const TileId next = isRiver(*world, tile) ? downstreamOf(*world, tile) : kInvalidTile;
		if (next == kInvalidTile || (world->data.flags[next] & kFlagLake) == 0) {
			continue;
		}
		const glm::dvec3	shore = glm::normalize(middleOf(*world, tile) + middleOf(*world, next));
		const WatersideDrop drop = findWatersideDrop(water, placeToward(water.planet(), shore));
		EXPECT_EQ(drop.water, SpawnWater::River);
		EXPECT_TRUE(drop.clear);
		EXPECT_EQ(world->data.flags[tileOf(water, drop.place)] & kFlagLake, 0);
		EXPECT_GE(metersToLake(water, drop.place), kLandingWaterDistanceMeters - kLandingWaterDistanceToleranceMeters - 2.5);
		++both;
	}
	EXPECT_GT(both, 1);
}

// The rules and the tiles are today's, so the places suggested are too.
TEST(PlanetLanding, SuggestsTheTilesTodaysFinderDoes) {
	const auto world = makeDrained(kEarthMeters, 24);
	for (const auto& [latitude, longitude] : {std::pair(-20.0, -20.0), std::pair(20.0, 60.0), std::pair(-10.0, 120.0)}) {
		const TileId tile = world->grid->fromLatLon(latitude, longitude);
		if (!isRiver(*world, tile)) {
			test_support::addLake(*world, tile);
		}
	}
	const PlanetWater			   water(world);
	const std::vector<Landing>	   landings = findSuggestedLandings(water, provisions(), {});
	const std::vector<LandingSite> today = findSuggestedLandingSites(world, provisions(), test_support::mainSheetOf(*world), {});
	ASSERT_EQ(landings.size(), kSuggestedSiteCount);
	ASSERT_EQ(landings.size(), today.size());
	bool hasLake = false;
	for (std::size_t i = 0; i < landings.size(); ++i) {
		EXPECT_EQ(landings[i].tile, today[i].tile);
		EXPECT_EQ(landings[i].feature, today[i].feature);
		EXPECT_EQ(landings[i].assessment.habitabilityScore, today[i].assessment.habitabilityScore);
		EXPECT_TRUE(landings[i].recommended());
		hasLake = hasLake || landings[i].feature == FreshWaterFeature::Lake;
		for (std::size_t j = 0; j < i; ++j) {
			const double apart = glm::dot(middleOf(*world, landings[i].tile), middleOf(*world, landings[j].tile));
			EXPECT_LE(apart, std::cos(kMinimumSiteSeparationDegrees * std::numbers::pi / 180.0));
		}
	}
	EXPECT_TRUE(hasLake);

	std::stop_source   stop;
	int				   checkpoints = 0;
	SuggestedSiteQuery query;
	query.stopToken = stop.get_token();
	query.checkpoint = [&] {
		if (++checkpoints == 3) {
			stop.request_stop();
		}
	};
	const std::vector<Landing> taken = findSuggestedLandings(water, provisions(), query);
	ASSERT_EQ(taken.size(), 1U);
	expectSame(taken.front(), landings.front());
}
