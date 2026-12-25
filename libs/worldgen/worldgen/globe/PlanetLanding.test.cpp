#include "PlanetLanding.h"
#include "PlanetWater.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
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
		for (const Biome biome : {Biome::TemperateGrassland, Biome::TemperateWetland}) {
			out[static_cast<std::size_t>(biome)] = {.foodSourcesPerSquareKilometer = 300.0F, .woodSourcesPerSquareKilometer = 300.0F};
		}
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
	std::map<int, int>	  checked; // by tens of degrees north
	for (TileId tile = 0; tile < world.grid->tileCount(); ++tile) {
		double latitude = 0.0;
		double longitude = 0.0;
		world.grid->latLonOf(tile, latitude, longitude);
		if (!isRiver(world, tile) || latitude < 0.0 || ++checked[static_cast<int>(latitude / 10.0)] > 1) {
			continue;
		}
		const Landing landing = resolveLanding(water, provisions(), middlePlace(water, tile));
		if (tile == world.grid->northPole()) {
			EXPECT_TRUE(landing.refused);
			continue;
		}
		ASSERT_TRUE(landing.drop.clear) << tile;
		EXPECT_EQ(landing.tile, tile);
		EXPECT_EQ(landing.feature, FreshWaterFeature::River);
		expectThirtyMeters(metersToRiver(water, landing.drop.place));
		EXPECT_NEAR(metersToRiver(water, landing.drop.place), static_cast<double>(landing.drop.waterDistanceMeters), 0.1);
		EXPECT_LE(groundDistanceMeters(water.planet(), landing.origin, landing.drop.place), kSpawnSearchRadiusMeters * std::numbers::sqrt2);
	}
	EXPECT_TRUE(checked.contains(0) && checked.contains(4) && checked.contains(6) && checked.contains(8) && checked.contains(9));
}

// On the river's way where it is 51 km from the pole.
TEST_P(PlanetLandingEverywhere, ComesDownBesideARiverNearThePole) {
	const PlanetWater	  water(makeCrossings(GetParam() * kEarthMeters, 400.0F));
	const GeneratedWorld& world = water.world();
	const WatersideDrop	  drop = findWatersideDrop(water, placeToward(water.planet(), spotNearThePole(world)), 800.0);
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
		if (isRiver(world, tile) || !isBeside || tile % 47 != 0) {
			continue;
		}
		const Landing landing = resolveLanding(water, provisions(), middlePlace(water, tile));
		EXPECT_TRUE(isRiver(world, landing.tile));
		EXPECT_TRUE(landing.recommended());
		expectSame(resolveLanding(water, provisions(), landing.origin), landing);
		++checked;
	}
	EXPECT_GT(checked, 2);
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

TEST(PlanetLanding, SuggestsTheBestTilesFarApart) {
	const auto world = makeDrained(kEarthMeters, 24);
	for (const auto& [latitude, longitude] : {std::pair(-20.0, -20.0), std::pair(20.0, 60.0), std::pair(-10.0, 120.0)}) {
		const TileId tile = world->grid->fromLatLon(latitude, longitude);
		if (!isRiver(*world, tile)) {
			test_support::addLake(*world, tile);
		}
	}
	// A wetland along some of the rivers, wide enough that they run under it alone.
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		const glm::dvec3 middle = middleOf(*world, tile);
		if (middle.y > 0.0 && std::abs(middle.x) < 0.5 && !isWaterTile(*world, tile)) {
			world->data.biome[tile] = static_cast<std::uint8_t>(Biome::TemperateWetland);
		}
	}
	const PlanetWater			   water(world);
	const std::vector<Landing>	   landings = findSuggestedLandings(water, provisions(), {});
	const std::vector<std::pair<TileId, int>> expected{{17, 5}, {340, 5}, {179, 5}, {484, 5}, {322, 5}, {662, 5}, {356, 5}, {4640, 5}, {5271, 5}, {479, 5}};
	ASSERT_EQ(landings.size(), kSuggestedSiteCount);
	ASSERT_EQ(landings.size(), expected.size());
	std::string features;
	for (const Landing& landing : landings) {
		features += landing.feature == FreshWaterFeature::Lake ? 'L' : 'R';
	}
	EXPECT_EQ(features, "RRRRRRRLLR");
	bool hasLake = false;
	bool hasWetland = false;
	for (std::size_t i = 0; i < landings.size(); ++i) {
		EXPECT_EQ(std::pair(landings[i].tile, landings[i].assessment.habitabilityScore), expected[i]);
		EXPECT_TRUE(landings[i].recommended());
		hasLake = hasLake || landings[i].feature == FreshWaterFeature::Lake;
		hasWetland = hasWetland || world->data.biome[landings[i].tile] == static_cast<std::uint8_t>(Biome::TemperateWetland);
		for (std::size_t j = 0; j < i; ++j) {
			const double apart = glm::dot(middleOf(*world, landings[i].tile), middleOf(*world, landings[j].tile));
			EXPECT_LE(apart, std::cos(kMinimumSiteSeparationDegrees * std::numbers::pi / 180.0));
		}
	}
	EXPECT_TRUE(hasLake);
	EXPECT_TRUE(hasWetland);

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

TEST(PlanetLanding, TheBarIsFreshWaterFoodWoodAndLivableSeasons) {
	const auto	 world = makeGrassland(kEarthMeters, 8);
	const TileId tile = tileAt(*world, 0.0, 0.0);

	const TileAssessment good = assessLandingTile(*world, provisions(), tile, WaterClass::River);
	EXPECT_TRUE(good.meetsBar());
	EXPECT_EQ(good.habitability, Habitability::Easy);
	EXPECT_FALSE(assessLandingTile(*world, provisions(), tile, WaterClass::RainFed).meetsBar());
	EXPECT_FALSE(assessLandingTile(*world, provisions(), tile, WaterClass::Coastal).meetsBar());

	constexpr auto		kGrassland = static_cast<std::size_t>(Biome::TemperateGrassland);
	BiomeProvisionTable noWood = provisions();
	noWood[kGrassland].woodSourcesPerSquareKilometer = 0.0F;
	EXPECT_FALSE(assessLandingTile(*world, noWood, tile, WaterClass::River).meetsBar());
	BiomeProvisionTable noFood = provisions();
	noFood[kGrassland].foodSourcesPerSquareKilometer = 0.0F;
	EXPECT_FALSE(assessLandingTile(*world, noFood, tile, WaterClass::River).meetsBar());

	// A mild year with a coldest season below -15 C.
	world->data.temperatureMean[tile] = 100;
	world->data.temperatureRange[tile] = 300;
	EXPECT_FALSE(assessLandingTile(*world, provisions(), tile, WaterClass::River).meetsBar());

	world->data.temperatureMean[tile] = -200;
	world->data.precipitation[tile] = 40;
	EXPECT_EQ(assessLandingTile(*world, BiomeProvisionTable{}, tile, WaterClass::RainFed).habitability, Habitability::Harsh);
}

// The pole's own tile is wider than the ground refused, and its river runs over the pole.
TEST(PlanetLanding, NobodyComesDownByAPole) {
	const PlanetWater water(makeCrossings(kEarthMeters, 400.0F));
	for (const double pole : {90.0, -90.0}) {
		const auto pickAt = [&](double meters) {
			const double degrees = meters / kEarthMeters * 180.0 / std::numbers::pi;
			return placeToward(water.planet(), toward(pole > 0.0 ? pole - degrees : pole + degrees, 70.0));
		};
		const Landing refused = resolveLanding(water, provisions(), pickAt(kUnbuildablePoleMeters - 10.0));
		EXPECT_TRUE(refused.refused);
		EXPECT_EQ(refused.origin, pickAt(kUnbuildablePoleMeters - 10.0));
		EXPECT_EQ(refused.feature, FreshWaterFeature::None);
		EXPECT_EQ(refused.drop.water, SpawnWater::None);

		const Landing landing = resolveLanding(water, provisions(), pickAt(kUnbuildablePoleMeters + 10.0));
		EXPECT_FALSE(landing.refused);
		EXPECT_GE(groundDistanceMeters(water.planet(), landing.origin, placeToward(water.planet(), toward(pole, 0.0))), kUnbuildablePoleMeters);
	}
}

// Land under the sea's level with no mark of its own.
TEST(PlanetLanding, APickBesideSunkenGroundIsOnTheCoast) {
	const auto			  world = makeGrassland(kEarthMeters, 16);
	const TileId		  tile = tileAt(*world, 0.0, 0.0);
	std::array<TileId, 6> around{};
	world->grid->neighbors(tile, around);
	world->data.elevation[around[0]] = -100.0F;
	const PlanetWater water(world);
	EXPECT_TRUE(isWaterTile(*world, around[0]));
	EXPECT_EQ(resolveLanding(water, provisions(), middlePlace(water, tile)).assessment.water, WaterClass::Coastal);
}

TEST(PlanetLanding, ANarrowSearchTakesTheFarthestFromWater) {
	const PlanetWater	water(makeCrossings(kEarthMeters, 400.0F));
	const TileId		tile = tileAt(water.world(), 0.0, 20.0);
	const WatersideDrop drop = findWatersideDrop(water, middlePlace(water, tile), 24.0);
	ASSERT_TRUE(isRiver(water.world(), tile));
	EXPECT_EQ(drop.water, SpawnWater::River);
	EXPECT_FALSE(drop.clear);
	EXPECT_GT(drop.waterDistanceMeters, 0.0F);
	EXPECT_LT(drop.waterDistanceMeters, kLandingWaterDistanceMeters - kLandingWaterDistanceToleranceMeters);
	EXPECT_NEAR(metersToRiver(water, drop.place), static_cast<double>(drop.waterDistanceMeters), 0.1);
}

// Where land, a lake, and the sea meet, from a place nearer the sea. Without the lake, the sea's shore.
TEST(PlanetLanding, ALakeComesBeforeANearerSea) {
	const auto			  world = makeGrassland(kEarthMeters, 24);
	const TileId		  land = tileAt(*world, 10.0, 10.0);
	std::array<TileId, 6> around{};
	const std::uint32_t	  count = world->grid->neighbors(land, around);
	const TileId		  sea = around[0];
	world->data.flags[sea] = kFlagOcean;
	world->data.elevation[sea] = -100.0F;
	world->data.biome[sea] = static_cast<std::uint8_t>(Biome::Ocean);
	const PlanetWater water(world);

	const auto tileToward = [&](const glm::dvec3& direction) {
		const glm::dvec3 unit = glm::normalize(direction);
		return world->grid->fromUnitVector({unit.x, unit.y, unit.z});
	};
	const glm::dvec3 middle = middleOf(*world, land);
	const glm::dvec3 out = glm::normalize(middleOf(*world, sea) - middle);
	const glm::dvec3 along = glm::normalize(glm::cross(middle, out));
	// Along the shore from its middle, that many metres back from it.
	const auto shoreAt = [&](double alongMeters, double backMeters) {
		const glm::dvec3 from = middle + along * (alongMeters / kEarthMeters);
		double			 inside = 0.0;
		double			 outside = 0.2;
		for (int halving = 0; halving < 50; ++halving) {
			const double half = 0.5 * (inside + outside);
			(tileToward(from + out * half) == land ? inside : outside) = half;
		}
		return glm::normalize(from + out * (inside - backMeters / kEarthMeters));
	};
	const auto beyondShore = [&](double alongMeters) { return tileToward(shoreAt(alongMeters, -5.0)); };
	double	   onSea = 0.0;
	double	   past = 400'000.0;
	ASSERT_EQ(beyondShore(onSea), sea);
	ASSERT_NE(beyondShore(past), sea);
	while (past - onSea > 1.0) {
		const double half = 0.5 * (onSea + past);
		(beyondShore(half) == sea ? onSea : past) = half;
	}
	const Place pick = placeToward(water.planet(), shoreAt(onSea - 100.0, 20.0));

	const WatersideDrop bySea = findWatersideDrop(water, pick);
	EXPECT_EQ(bySea.water, SpawnWater::Ocean);
	EXPECT_TRUE(bySea.clear);
	EXPECT_NEAR(bySea.waterDistanceMeters, kLandingWaterDistanceMeters, kLandingWaterDistanceToleranceMeters);

	const TileId lake = beyondShore(past + 5.0);
	ASSERT_TRUE(std::find(around.begin(), around.begin() + count, lake) != around.begin() + count);
	test_support::addLake(*world, lake);
	const PlanetWater	withLake(world);
	const WatersideDrop byLake = findWatersideDrop(withLake, pick);
	EXPECT_EQ(byLake.water, SpawnWater::Lake);
	EXPECT_TRUE(byLake.clear);
	expectThirtyMeters(metersToLake(withLake, byLake.place));
	EXPECT_GT(groundDistanceMeters(water.planet(), pick, byLake.place), groundDistanceMeters(water.planet(), pick, bySea.place));
}

namespace {

	// Rivers in the west, each long enough for several landings, and lakes in the east.
	std::shared_ptr<GeneratedWorld> riversWestLakesEast(bool withLakes) {
		auto world = test_support::grasslandWorld({.landLonDeg = 70.0});
		for (const double latitude : {-40.0, -20.0, 0.0, 20.0, 40.0}) {
			test_support::carveRiver(*world, tileAt(*world, latitude, -65.0), tileAt(*world, latitude, -10.0));
		}
		if (withLakes) {
			for (const auto& [latitude, longitude] :
				 {std::pair(-30.0, 30.0), std::pair(0.0, 30.0), std::pair(30.0, 30.0), std::pair(-15.0, 55.0), std::pair(15.0, 55.0)}) {
				test_support::addLake(*world, tileAt(*world, latitude, longitude));
			}
		}
		return world;
	}

	std::size_t countOf(const std::vector<Landing>& landings, FreshWaterFeature feature) {
		return static_cast<std::size_t>(std::ranges::count(landings, feature, &Landing::feature));
	}

} // namespace

TEST(PlanetLanding, OneKindOfWaterStopsAtItsShareWhileTheOtherHasTiles) {
	const PlanetWater riversOnly(riversWestLakesEast(false));
	EXPECT_GT(countOf(findSuggestedLandings(riversOnly, provisions(), {}), FreshWaterFeature::River), kMaximumSitesOfOneKind);
	const PlanetWater		   both(riversWestLakesEast(true));
	const std::vector<Landing> landings = findSuggestedLandings(both, provisions(), {});
	EXPECT_EQ(countOf(landings, FreshWaterFeature::River), kMaximumSitesOfOneKind);
	EXPECT_EQ(countOf(landings, FreshWaterFeature::Lake), kSuggestedSiteCount - kMaximumSitesOfOneKind);
}

// A forest in the south and grassland in the north, whose tiles come first where all else is equal.
TEST(PlanetLanding, SuggestsTheRicherGroundAndTheBiomeAskedFor) {
	const auto world = riversWestLakesEast(false);
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		if (middleOf(*world, tile).z < 0.0 && !isWaterTile(*world, tile)) {
			world->data.biome[tile] = static_cast<std::uint8_t>(Biome::TemperateDeciduousForest);
		}
	}
	const PlanetWater	water(world);
	constexpr auto		kForest = static_cast<std::size_t>(Biome::TemperateDeciduousForest);
	BiomeProvisionTable equal = provisions();
	equal[kForest] = equal[static_cast<std::size_t>(Biome::TemperateGrassland)];
	BiomeProvisionTable ample = equal;
	ample[kForest] = {kAmpleFoodSourcesPerSquareKilometer, kAmpleWoodSourcesPerSquareKilometer};

	SuggestedSiteQuery one;
	one.maximumSites = 1;
	const auto firstOf = [&](const BiomeProvisionTable& table, const SuggestedSiteQuery& query) {
		const std::vector<Landing> landings = findSuggestedLandings(water, table, query);
		EXPECT_EQ(landings.size(), 1U);
		return landings.empty() ? Landing{} : landings.front();
	};
	const Landing plain = firstOf(equal, one);
	const Landing richer = firstOf(ample, one);
	const Landing askedFor = firstOf(equal, quickStartSiteQuery());
	ASSERT_NE(plain.tile, kInvalidTile);
	ASSERT_NE(richer.tile, kInvalidTile);
	ASSERT_NE(askedFor.tile, kInvalidTile);
	EXPECT_EQ(static_cast<Biome>(world->data.biome[plain.tile]), Biome::TemperateGrassland);
	EXPECT_EQ(static_cast<Biome>(world->data.biome[richer.tile]), Biome::TemperateDeciduousForest);
	EXPECT_EQ(richer.assessment.habitabilityScore, plain.assessment.habitabilityScore + 1);
	EXPECT_EQ(static_cast<Biome>(world->data.biome[askedFor.tile]), Biome::TemperateDeciduousForest);
	EXPECT_EQ(askedFor.assessment.habitabilityScore, plain.assessment.habitabilityScore);
}

TEST(PlanetLanding, SuggestsNothingWithoutWoodPastFortyFiveDegreesOrOnceStopped) {
	const PlanetWater	water(riversWestLakesEast(true));
	BiomeProvisionTable noWood = provisions();
	for (BiomeProvisions& biome : noWood) {
		biome.woodSourcesPerSquareKilometer = 0.0F;
	}
	EXPECT_TRUE(findSuggestedLandings(water, noWood, {}).empty());

	const auto far = test_support::grasslandWorld({});
	test_support::carveRiver(*far, tileAt(*far, 52.0, -10.0), tileAt(*far, 52.0, 20.0));
	const PlanetWater farWater(far);
	EXPECT_TRUE(resolveLanding(farWater, provisions(), middlePlace(farWater, tileAt(*far, 52.0, -10.0))).recommended());
	EXPECT_TRUE(findSuggestedLandings(farWater, provisions(), {}).empty());

	std::stop_source   stop;
	int				   checkpoints = 0;
	SuggestedSiteQuery query;
	query.stopToken = stop.get_token();
	query.checkpoint = [&] {
		++checkpoints;
		stop.request_stop();
	};
	EXPECT_TRUE(findSuggestedLandings(water, provisions(), query).empty());
	EXPECT_EQ(checkpoints, 1);
}
