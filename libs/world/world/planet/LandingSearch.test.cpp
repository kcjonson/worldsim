#include "LandingSearch.h"

#include "world/Biome.h"
#include "world/globe/GroundKeeper.h"
#include "world/globe/GroundSamples.test.h"
#include "world/globe/GroundTestWorld.h"

#include <worldgen/globe/PlanetWater.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <stop_token>
#include <utility>
#include <vector>

using namespace world;
using namespace worldgen;
using namespace worldgen::globe::testing;
using geometry::globe::Frame;
using geometry::globe::groundDistanceMeters;
using geometry::globe::Place;
using geometry::globe::placeToward;
using geometry::globe::ShoreLink;
using world::Biome;
using worldgen::globe::Landing;
using worldgen::globe::unitToward;
using worldgen::globe::WatersideDrop;

namespace {

	BiomeProvisionTable provisions() {
		BiomeProvisionTable out{};
		for (const Biome biome : {Biome::TemperateGrassland, Biome::TemperateWetland, Biome::TropicalRainforest}) {
			out[static_cast<std::size_t>(biome)] = {.foodSourcesPerSquareKilometer = 300.0F, .woodSourcesPerSquareKilometer = 300.0F};
		}
		return out;
	}

	PlanetGround groundOf(const std::shared_ptr<const GeneratedWorld>& world) {
		const auto planet = geometry::globe::Planet::ofRadiusMeters(world->derived.planetRadiusMeters);
		return {world, std::make_shared<const world::globe::GroundChunks>(planet)};
	}

	Place middlePlace(const PlanetGround& ground, TileId tile) {
		return placeToward(ground.water().planet(), middleOf(ground.water().world(), tile));
	}

	TileId tileOf(const PlanetGround& ground, const Place& place) {
		const glm::dvec3 direction = unitToward(place);
		return ground.water().world().grid->fromUnitVector({direction.x, direction.y, direction.z});
	}

	// The water of the chunks as the game makes them, for what a crew would find there. The rest of their ground takes most of the
	// time, and is made in TheWaterOfAPlanetsGroundIsItsWaterAlone.
	class GameGround {
	  public:
		explicit GameGround(const PlanetGround& ground)
			: ground(ground) {}

		bool isDry(const Place& place) { return !chunk(ground.chunks()->chunkAt(place)).answers.isInsideWater(place); }

		struct Shore {
			double				 meters = std::numeric_limits<double>::max();
			std::optional<Biome> biome; // just into its water
		};
		// Of those within `looksMeters`, and maybe of some farther.
		Shore nearestShore(const Place& place, double looksMeters = 40.0) {
			const Frame						  frame(ground.water().planet(), place);
			std::set<world::globe::ChunkName> names;
			for (int side = 0; side < 9; ++side) {
				names.insert(ground.chunks()->chunkAt(frame.toPlace(glm::dvec2(looksMeters * (side % 3 - 1), looksMeters * (side / 3 - 1))))
				);
			}
			Shore out;
			for (const world::globe::ChunkName name : names) {
				for (const ShoreLink& shore : chunk(name).water.shores) {
					const glm::dvec2 from = frame.toMeters(shore.from);
					const glm::dvec2 along = frame.toMeters(shore.to) - from;
					const double	 share = std::clamp(-glm::dot(from, along) / std::max(glm::dot(along, along), 1.0e-12), 0.0, 1.0);
					const glm::dvec2 at = from + along * share;
					if (glm::length(at) < out.meters) {
						out = {.meters = glm::length(at)};
						for (const double past : {0.25, 0.5, 1.0, 2.0}) {
							const Place inWater = frame.toPlace(at * (1.0 + past / std::max(glm::length(at), 1.0e-6)));
							const auto	biome = chunk(ground.chunks()->chunkAt(inWater)).answers.biomeAt(inWater);
							out.biome = !out.biome || (biome && isBiomeWater(*biome)) ? biome : out.biome;
						}
					}
				}
			}
			return out;
		}

		void expectGood(const Landing& landing) {
			ASSERT_TRUE(landing.drop.clear);
			EXPECT_TRUE(isDry(landing.drop.place));
			const Shore shore = nearestShore(landing.drop.place);
			EXPECT_NEAR(shore.meters, kLandingWaterDistanceMeters, kLandingWaterDistanceToleranceMeters + 0.1);
			EXPECT_NEAR(shore.meters, static_cast<double>(landing.drop.waterDistanceMeters), 0.1);
			EXPECT_EQ(shore.biome == Biome::Lake, landing.feature == FreshWaterFeature::Lake);
		}

	  private:
		const world::globe::KeptGround& chunk(world::globe::ChunkName name) {
			std::unique_ptr<world::globe::KeptGround>& kept = made[name];
			if (!kept) {
				kept = std::make_unique<world::globe::KeptGround>(
					*ground.chunks(),
					world::globe::testing::waterAsGround(*ground.chunks(), name, ground.makeWater(name)),
					defaultSurfaceFieldParams()
				);
			}
			return *kept;
		}

		const PlanetGround&															 ground;
		std::map<world::globe::ChunkName, std::unique_ptr<world::globe::KeptGround>> made;
	};

	void expectSame(const Landing& actual, const Landing& expected) {
		EXPECT_EQ(actual.origin, expected.origin);
		EXPECT_EQ(actual.tile, expected.tile);
		EXPECT_EQ(actual.feature, expected.feature);
		EXPECT_EQ(actual.drop.place, expected.drop.place);
		EXPECT_EQ(actual.drop.waterDistanceMeters, expected.drop.waterDistanceMeters);
	}

} // namespace

class LandingSearchEverywhere : public ::testing::TestWithParam<double> {};
INSTANTIATE_TEST_SUITE_P(Earths, LandingSearchEverywhere, ::testing::Values(0.1, 1.0, 10.0));

// By a lake, and on our Earth by a river and by one near a pole too.
TEST_P(LandingSearchEverywhere, TheWaterOfAPlanetsGroundIsItsWaterAlone) {
	const auto	 world = makeCrossings(GetParam() * kEarthMeters, 400.0F);
	const TileId lake = world->grid->fromLatLon(-45.0, 180.0);
	test_support::addLake(*world, lake);
	const PlanetGround	  ground = groundOf(world);
	std::array<TileId, 6> around{};
	world->grid->neighbors(lake, around);
	const Place byLake = resolveLanding(ground, provisions(), middlePlace(ground, around[0])).drop.place;
	std::vector<Place> places = {byLake};
	if (GetParam() == 1.0) {
		places.push_back(middlePlace(ground, tileAt(*world, 0.0, 20.0)));
		places.push_back(placeToward(ground.water().planet(), spotNearThePole(*world)));
	}
	for (const Place& place : places) {
		const world::globe::ChunkName	name = ground.chunks()->chunkAt(place);
		const world::globe::ChunkGround whole = ground.make(name);
		const world::globe::ChunkWater	alone = ground.makeWater(name);
		SCOPED_TRACE(::testing::Message() << "band " << name.band << " number " << name.number);
		EXPECT_FALSE(whole.water.shores.empty());
		EXPECT_EQ(alone.outline.shores, whole.water.shores);
		EXPECT_EQ(alone.outline.coveredBorder, whole.water.coveredBorder);
		EXPECT_EQ(alone.outline.shoresBeyond, whole.water.shoresBeyond);
		EXPECT_EQ(alone.biomes.has_value(), place == byLake);
		for (const world::globe::MeshPoint& point : ground.chunks()->border(name)) {
			ASSERT_EQ(alone.biomes ? alone.biomes->at(point) : Biome::TemperateGrassland, whole.biomes.at(point));
		}
	}
}

TEST_P(LandingSearchEverywhere, ComesDownThirtyMetersFromItsRiver) {
	const auto		   world = makeCrossings(GetParam() * kEarthMeters, 400.0F);
	const PlanetGround ground = groundOf(world);
	GameGround		   game(ground);
	std::set<int>	   checked; // tens of degrees north
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		double latitude = 0.0;
		double longitude = 0.0;
		world->grid->latLonOf(tile, latitude, longitude);
		if (!isRiver(*world, tile) || latitude < 0.0 || latitude > 89.0 || !checked.insert(static_cast<int>(latitude / 10.0)).second) {
			continue;
		}
		SCOPED_TRACE(tile);
		const Landing landing = resolveLanding(ground, provisions(), middlePlace(ground, tile));
		EXPECT_EQ(landing.tile, tile);
		EXPECT_EQ(landing.feature, FreshWaterFeature::River);
		game.expectGood(landing);
		EXPECT_LE(
			groundDistanceMeters(ground.water().planet(), landing.origin, landing.drop.place),
			kSpawnSearchRadiusMeters * std::numbers::sqrt2
		);
	}
	EXPECT_TRUE(checked.contains(0) && checked.contains(4) && checked.contains(6) && checked.contains(8));
}

// On the river's way where it is 51 km from the pole.
TEST_P(LandingSearchEverywhere, ComesDownBesideARiverNearThePole) {
	const auto						   world = makeCrossings(GetParam() * kEarthMeters, 400.0F);
	const PlanetGround				   ground = groundOf(world);
	const std::optional<WatersideDrop> drop =
		findWatersideDrop(ground, placeToward(ground.water().planet(), spotNearThePole(*world)), 800.0);
	ASSERT_TRUE(drop.has_value());
	EXPECT_EQ(drop->water, SpawnWater::River);
	GameGround(ground).expectGood({.origin = drop->place, .feature = FreshWaterFeature::River, .drop = *drop});
}

// A lake's shore winds up to some hundreds of metres to either side of where its tile ends. All four on our Earth, and on the
// smallest and the largest two each.
TEST_P(LandingSearchEverywhere, ComesDownThirtyMetersFromALake) {
	const auto			world = makeGrassland(GetParam() * kEarthMeters, 24);
	std::vector<TileId> lakes;
	for (const auto& [latitude, longitude] :
		 {std::pair(0.0, 20.0), std::pair(45.0, 180.0), std::pair(-60.0, 70.0), std::pair(80.0, -90.0)}) {
		lakes.push_back(world->grid->fromLatLon(latitude, longitude));
		test_support::addLake(*world, lakes.back());
	}
	const PlanetGround ground = groundOf(world);
	const std::size_t first = GetParam() > 1.0 ? 1 : 0;
	for (std::size_t i = first; i < lakes.size(); i += GetParam() == 1.0 ? 1 : 2) { // each from another side
		std::array<TileId, 6> around{};
		world->grid->neighbors(lakes[i], around);
		const TileId beside = around[i];
		SCOPED_TRACE(beside);
		const Landing landing = resolveLanding(ground, provisions(), middlePlace(ground, beside));
		EXPECT_EQ(landing.tile, beside);
		EXPECT_EQ(landing.feature, FreshWaterFeature::Lake);
		EXPECT_EQ(landing.drop.water, SpawnWater::Lake);
		GameGround(ground).expectGood(landing);
	}
}

// The pick at 14.5 N 108.0 E of the planet with this seed, where the first crew was put on an island with the shore 76 m from
// where the search took it to be.
TEST(LandingSearch, APickJustOffALakesTileComesDownOnDryGround) {
	const auto world = makeGrassland(kEarthMeters, 256);
	world->params.seed = 9060867847153707372U;
	const TileId lake = world->grid->fromLatLon(14.5, 108.0);
	test_support::addLake(*world, lake);
	const PlanetGround	  ground = groundOf(world);
	GameGround			  game(ground);
	std::array<TileId, 6> around{};
	const std::uint32_t	  count = world->grid->neighbors(lake, around);
	for (std::uint32_t side = 0; side < count; side += 2) {
		SCOPED_TRACE(side);
		// On the line between the two, and a little to the land's side of it.
		const glm::dvec3 land = middleOf(*world, around[side]);
		const glm::dvec3 pick = glm::normalize(land * 1.01 + middleOf(*world, lake));
		game.expectGood(resolveLanding(ground, provisions(), placeToward(ground.water().planet(), pick)));

		const std::optional<WatersideDrop> drop = findWatersideDrop(ground, placeToward(ground.water().planet(), pick));
		EXPECT_TRUE(!drop || game.isDry(drop->place));
	}
}

// All of a wetland is under water. These two, a few tiles wide, lie on the grid's seams and off them.
TEST(LandingSearch, APickInAWetlandComesAshoreOnTheNearestLand) {
	const auto			world = makeGrassland(kEarthMeters, 256);
	const std::array	middles = {toward(30.0, 40.0), toward(26.0, 72.0)};
	constexpr double	kHalfWidth = 0.02;
	std::vector<TileId> dry;
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		const glm::dvec3 middle = middleOf(*world, tile);
		if (std::ranges::any_of(middles, [&](const glm::dvec3& at) { return glm::distance(at, middle) < kHalfWidth; })) {
			world->data.biome[tile] = static_cast<std::uint8_t>(Biome::TropicalWetland);
		} else {
			dry.push_back(tile);
		}
	}
	const PlanetGround ground = groundOf(world);
	for (const glm::dvec3& middle : middles) {
		for (const glm::dvec3& aside : {glm::dvec3(0.0), glm::dvec3(0.003, 0.0, 0.006), glm::dvec3(0.0, 0.005, -0.004)}) {
			const glm::dvec3 pick = glm::normalize(middle + aside);
			const auto		 fromPick = [&](TileId tile) {
				  return glm::distance(middleOf(*world, tile), pick);
			};
			const Landing landing = resolveLanding(ground, provisions(), placeToward(ground.water().planet(), pick));
			EXPECT_EQ(landing.tile, std::ranges::min(dry, {}, fromPick));
			EXPECT_EQ(landing.feature, FreshWaterFeature::None);
			EXPECT_EQ(landing.drop.water, SpawnWater::None);
			GameGround game(ground);
			EXPECT_TRUE(game.isDry(landing.drop.place));
			EXPECT_GE(
				game.nearestShore(landing.drop.place).meters, kLandingWaterDistanceMeters - kLandingWaterDistanceToleranceMeters - 0.1
			);
		}
	}

	std::stop_source stopped;
	stopped.request_stop();
	EXPECT_TRUE(resolveLanding(ground, provisions(), placeToward(ground.water().planet(), middles[0]), stopped.get_token()).refused);
}

TEST(LandingSearch, APickWithNoDryLandAnywhereIsRefused) {
	const auto world = makeGrassland(kEarthMeters, 256);
	std::ranges::fill(world->data.biome, static_cast<std::uint8_t>(Biome::TemperateWetland));
	const PlanetGround ground = groundOf(world);
	EXPECT_TRUE(resolveLanding(ground, provisions(), placeToward(ground.water().planet(), toward(10.0, 10.0))).refused);
}

TEST(LandingSearch, KeepsItsDistanceFromAPond) {
	const auto world = makeGrassland(kEarthMeters, 24);
	std::ranges::fill(world->data.biome, static_cast<std::uint8_t>(Biome::TropicalRainforest));
	std::ranges::fill(world->data.precipitation, std::uint16_t{2000});
	const PlanetGround ground = groundOf(world);
	const auto		   ponds = ground.water().around({.middle = toward(5.0, 5.0), .reachMeters = 3'000.0}).ponds;
	ASSERT_GT(ponds.size(), 2U);
	GameGround game(ground);
	for (std::size_t i = 0; i < 3; ++i) {
		SCOPED_TRACE(i);
		const Frame						   frame(ground.water().planet(), ponds[i].middle);
		const Place						   beside = frame.toPlace(glm::dvec2(ponds[i].farthestRimMeters() + 3.0, 0.0));
		const std::optional<WatersideDrop> drop = findWatersideDrop(ground, beside);
		ASSERT_TRUE(drop.has_value());
		EXPECT_TRUE(game.isDry(drop->place));
		EXPECT_GE(game.nearestShore(drop->place).meters, kLandingWaterDistanceMeters - kLandingWaterDistanceToleranceMeters - 0.1);
	}
}

// Where all but the river's own tiles is wetland, and those are little wider than it.
TEST(LandingSearch, ARiverWithNoClearDropIsNoFeature) {
	const auto world = makeGrassland(40'000.0, 250);
	test_support::carveRiver(*world, tileAt(*world, 0.0, 10.0), tileAt(*world, 0.0, 50.0));
	std::ranges::fill(world->data.flowAccum, 10'000.0F);
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		if (!isRiver(*world, tile)) {
			world->data.biome[tile] = static_cast<std::uint8_t>(Biome::TemperateWetland);
		}
	}
	const PlanetGround ground = groundOf(world);
	int				   narrow = 0;
	for (const double longitude : {20.0, 30.0}) {
		const Place						   middle = middlePlace(ground, tileAt(*world, 0.0, longitude));
		const std::optional<WatersideDrop> drop = findWatersideDrop(ground, middle);
		narrow += drop && drop->water == SpawnWater::River && !drop->clear ? 1 : 0;
		const Landing landing = resolveLanding(ground, provisions(), middle);
		EXPECT_TRUE(landing.drop.clear || landing.feature == FreshWaterFeature::None);
	}
	EXPECT_EQ(narrow, 2);
}

TEST(LandingSearch, APickByARiverGoesToItAndStaysThere) {
	const auto		   world = makeCrossings(kEarthMeters, 400.0F);
	const PlanetGround ground = groundOf(world);
	int				   checked = 0;
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		std::array<TileId, 6> around{};
		const std::uint32_t	  count = world->grid->neighbors(tile, around);
		const bool isBeside = std::any_of(around.begin(), around.begin() + count, [&](TileId other) { return isRiver(*world, other); });
		if (isRiver(*world, tile) || !isBeside || tile % 47 != 0) {
			continue;
		}
		const Landing landing = resolveLanding(ground, provisions(), middlePlace(ground, tile));
		EXPECT_TRUE(isRiver(*world, landing.tile));
		EXPECT_TRUE(landing.recommended());
		expectSame(resolveLanding(ground, provisions(), landing.origin), landing);
		++checked;
	}
	EXPECT_GT(checked, 2);
}

TEST(LandingSearch, ADryPickStaysWhereItIs) {
	const PlanetGround ground = groundOf(makeGrassland(kEarthMeters, 16));
	const Place		   pick = placeToward(ground.water().planet(), toward(61.0, 12.0));
	const Landing	   landing = resolveLanding(ground, provisions(), pick);
	EXPECT_EQ(landing.origin, pick);
	EXPECT_EQ(landing.drop.place, pick);
	EXPECT_EQ(landing.drop.water, SpawnWater::None);
	EXPECT_FALSE(landing.drop.clear);
	EXPECT_EQ(landing.feature, FreshWaterFeature::None);
	EXPECT_EQ(landing.assessment.water, WaterClass::RainFed);
	EXPECT_FALSE(landing.recommended());
}

// Where a river comes to a lake, with both in reach.
TEST(LandingSearch, ARiverComesBeforeANearerLake) {
	const auto		   world = makeSmallTiles();
	const PlanetGround ground = groundOf(world);
	int				   both = 0;
	for (TileId tile = 0; tile < world->grid->tileCount() && both < 3; ++tile) {
		const TileId next = isRiver(*world, tile) ? downstreamOf(*world, tile) : kInvalidTile;
		if (next == kInvalidTile || (world->data.flags[next] & kFlagLake) == 0) {
			continue;
		}
		const glm::dvec3				   shore = glm::normalize(middleOf(*world, tile) + middleOf(*world, next));
		const std::optional<WatersideDrop> drop = findWatersideDrop(ground, placeToward(ground.water().planet(), shore), 400.0);
		if (!drop) { // the lake came over all of it, or a pole is too near
			GameGround	game(ground);
			const Frame frame(ground.water().planet(), placeToward(ground.water().planet(), shore));
			for (int step = 0; step < 25; ++step) {
				const Place	 place = frame.toPlace(glm::dvec2(200.0 * (step % 5 - 2), 200.0 * (step / 5 - 2)));
				const double toPole = std::acos(std::min(std::abs(unitToward(place).z), 1.0)) * world->derived.planetRadiusMeters;
				EXPECT_TRUE(toPole < kUnbuildablePoleMeters || !game.isDry(place));
			}
			continue;
		}
		EXPECT_EQ(drop->water, SpawnWater::River);
		GameGround(ground).expectGood({.origin = drop->place, .feature = FreshWaterFeature::River, .drop = *drop});
		++both;
	}
	EXPECT_EQ(both, 3);
}

TEST(LandingSearch, SuggestsPlacesApartByRiversAndLakesOnDryGround) {
	const auto world = makeDrained(kEarthMeters, 24);
	for (const auto& [latitude, longitude] : {std::pair(-20.0, -20.0), std::pair(20.0, 60.0), std::pair(-10.0, 120.0)}) {
		const TileId tile = world->grid->fromLatLon(latitude, longitude);
		if (!isRiver(*world, tile)) {
			test_support::addLake(*world, tile);
		}
	}
	// Under a wetland there is no river to be beside.
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		const glm::dvec3 middle = middleOf(*world, tile);
		if (middle.y > 0.0 && std::abs(middle.x) < 0.5 && !isWaterTile(*world, tile)) {
			world->data.biome[tile] = static_cast<std::uint8_t>(Biome::TemperateWetland);
		}
	}
	const PlanetGround		   ground = groundOf(world);
	const std::vector<Landing> landings = findSuggestedLandings(ground, provisions(), {});
	ASSERT_EQ(landings.size(), kSuggestedSiteCount);
	bool hasLake = false;
	for (std::size_t i = 0; i < landings.size(); ++i) {
		SCOPED_TRACE(i);
		GameGround(ground).expectGood(landings[i]);
		EXPECT_TRUE(landings[i].recommended());
		EXPECT_NE(world->data.biome[landings[i].tile], static_cast<std::uint8_t>(Biome::TemperateWetland));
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
	const std::vector<Landing> taken = findSuggestedLandings(ground, provisions(), query);
	ASSERT_EQ(taken.size(), 1U);
	expectSame(taken.front(), landings.front());
}

TEST(LandingSearch, TheBarIsFreshWaterFoodWoodAndLivableSeasons) {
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

// A tile is wider than the ground refused, and rivers run over the poles, so many of these picks are by a river whose tile's
// middle is too near.
TEST_P(LandingSearchEverywhere, NobodyComesDownByAPole) {
	const double	   radius = GetParam() * kEarthMeters;
	const PlanetGround ground = groundOf(makeCrossings(radius, 400.0F));
	for (const double pole : {90.0, -90.0}) {
		SCOPED_TRACE(pole);
		const auto pickAt = [&](double meters, double longitude) {
			const double degrees = meters / radius * 180.0 / std::numbers::pi;
			return placeToward(ground.water().planet(), toward(pole > 0.0 ? pole - degrees : pole + degrees, longitude));
		};
		const auto toPole = [&](const Place& place) {
			return groundDistanceMeters(ground.water().planet(), place, placeToward(ground.water().planet(), toward(pole, 0.0)));
		};
		for (const double longitude : {-80.0, -40.0, 40.0, 140.0}) {
			SCOPED_TRACE(longitude);
			for (const double meters : {0.0, 25'000.0, kUnbuildablePoleMeters - 10.0}) {
				const Place	  pick = pickAt(meters, longitude);
				const Landing landing = resolveLanding(ground, provisions(), pick);
				EXPECT_TRUE(landing.refused);
				EXPECT_FALSE(landing.recommended());
				EXPECT_EQ(landing.origin, pick);
				EXPECT_EQ(landing.feature, FreshWaterFeature::None);
				EXPECT_EQ(landing.drop.water, SpawnWater::None);
			}
			for (const double meters : {10.0, 200.0, 2'000.0, 4'800.0, 10'000.0}) {
				SCOPED_TRACE(meters);
				const Landing landing = resolveLanding(ground, provisions(), pickAt(kUnbuildablePoleMeters + meters, longitude));
				EXPECT_FALSE(landing.refused);
				EXPECT_GE(toPole(landing.origin), kUnbuildablePoleMeters);
				EXPECT_GE(toPole(landing.drop.place), kUnbuildablePoleMeters);
			}
		}
	}
}

// The middle of a river's tile, where its landing's origin goes, just inside the limit and just outside it.
TEST(LandingSearch, NeitherTheOriginNorTheDropIsPastThePolesLimit) {
	const auto		 world = makeCrossings(kEarthMeters, 400.0F);
	const TileId	 tile = downstreamOf(*world, world->grid->northPole());
	const glm::dvec3 middle = middleOf(*world, tile);
	const glm::dvec3 away = glm::normalize(glm::dvec3(middle.x, middle.y, 0.0));
	const double	 angle = std::acos(middle.z);
	for (const double past : {-20.0, 1.0}) {
		SCOPED_TRACE(past);
		const double radius = (kUnbuildablePoleMeters + past) / angle;
		world->derived.planetRadiusMeters = radius;
		const PlanetGround ground = groundOf(world);
		const auto		   toPole = [&](const Place& place) {
			return std::acos(unitToward(place).z) * radius;
		};
		const Place	  pick = placeToward(ground.water().planet(), glm::normalize(middle + away * (1'000.0 / radius)));
		const Landing landing = resolveLanding(ground, provisions(), pick);
		ASSERT_EQ(tileOf(ground, pick), tile);
		EXPECT_FALSE(landing.refused);
		EXPECT_EQ(landing.origin == middlePlace(ground, tile), past > 0.0);
		EXPECT_GE(toPole(landing.origin), kUnbuildablePoleMeters);
		EXPECT_GE(toPole(landing.drop.place), kUnbuildablePoleMeters);
	}
}

// Land under the sea's level with no mark of its own.
TEST(LandingSearch, APickBesideSunkenGroundIsOnTheCoast) {
	const auto			  world = makeGrassland(kEarthMeters, 16);
	const TileId		  tile = tileAt(*world, 0.0, 0.0);
	std::array<TileId, 6> around{};
	world->grid->neighbors(tile, around);
	world->data.elevation[around[0]] = -100.0F;
	const PlanetGround ground = groundOf(world);
	EXPECT_TRUE(isWaterTile(*world, around[0]));
	EXPECT_EQ(resolveLanding(ground, provisions(), middlePlace(ground, tile)).assessment.water, WaterClass::Coastal);
}

TEST(LandingSearch, ANarrowSearchTakesTheFarthestFromWater) {
	const auto						   world = makeCrossings(kEarthMeters, 400.0F);
	const PlanetGround				   ground = groundOf(world);
	const TileId					   tile = tileAt(*world, 0.0, 20.0);
	const std::optional<WatersideDrop> drop = findWatersideDrop(ground, middlePlace(ground, tile), 24.0);
	ASSERT_TRUE(isRiver(*world, tile));
	ASSERT_TRUE(drop.has_value());
	EXPECT_EQ(drop->water, SpawnWater::River);
	EXPECT_FALSE(drop->clear);
	EXPECT_LT(drop->waterDistanceMeters, kLandingWaterDistanceMeters - kLandingWaterDistanceToleranceMeters);
	GameGround game(ground);
	EXPECT_TRUE(game.isDry(drop->place));
	const double farthest = game.nearestShore(drop->place).meters;
	EXPECT_NEAR(farthest, static_cast<double>(drop->waterDistanceMeters), 0.1);
	const Frame frame(ground.water().planet(), middlePlace(ground, tile));
	for (int step = 0; step < 81; ++step) {
		const Place other = frame.toPlace(glm::dvec2(6.0 * (step % 9 - 4), 6.0 * (step / 9 - 4)));
		EXPECT_TRUE(!game.isDry(other) || game.nearestShore(other).meters <= farthest + 0.1);
	}
}

// Along the shore of a land tile with a lake on one side and the sea on the next, where they meet.
TEST(LandingSearch, ALakeComesBeforeANearerSea) {
	const auto			  world = makeGrassland(kEarthMeters, 24);
	const TileId		  land = tileAt(*world, 10.0, 10.0);
	std::array<TileId, 6> around{};
	const std::uint32_t	  count = world->grid->neighbors(land, around);
	const TileId		  sea = around[0];
	world->data.flags[sea] = kFlagOcean;
	world->data.elevation[sea] = -100.0F;
	world->data.biome[sea] = static_cast<std::uint8_t>(Biome::Ocean);
	const auto beside = std::find_if(around.begin() + 1, around.begin() + count, [&](TileId tile) {
		std::array<TileId, 6> next{};
		const std::uint32_t	  nextCount = world->grid->neighbors(tile, next);
		return std::find(next.begin(), next.begin() + nextCount, sea) != next.begin() + nextCount;
	});
	ASSERT_NE(beside, around.begin() + count);
	test_support::addLake(*world, *beside);
	const PlanetGround ground = groundOf(world);
	const Frame		   corner(
		   ground.water().planet(),
		   placeToward(ground.water().planet(), glm::normalize(middleOf(*world, land) + middleOf(*world, sea) + middleOf(*world, *beside)))
	   );
	GameGround game(ground);
	int		   nearerSea = 0;
	for (int step = 0; step < 169 && nearerSea < 2; ++step) {
		const Place origin = corner.toPlace(glm::dvec2(100.0 * (step % 13 - 6), 100.0 * (step / 13 - 6)));
		if (!game.isDry(origin) || game.nearestShore(origin, kSpawnSearchRadiusMeters).biome != Biome::Ocean) {
			continue;
		}
		const std::optional<WatersideDrop> drop = findWatersideDrop(ground, origin);
		if (drop && drop->water == SpawnWater::Lake) {
			game.expectGood({.origin = origin, .feature = FreshWaterFeature::Lake, .drop = *drop});
			++nearerSea;
		}
	}
	EXPECT_EQ(nearerSea, 2);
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

TEST(LandingSearch, OneKindOfWaterStopsAtItsShareWhileTheOtherHasTiles) {
	const PlanetGround riversOnly = groundOf(riversWestLakesEast(false));
	EXPECT_GT(countOf(findSuggestedLandings(riversOnly, provisions(), {}), FreshWaterFeature::River), kMaximumSitesOfOneKind);
	const PlanetGround		   both = groundOf(riversWestLakesEast(true));
	const std::vector<Landing> landings = findSuggestedLandings(both, provisions(), {});
	EXPECT_EQ(countOf(landings, FreshWaterFeature::River), kMaximumSitesOfOneKind);
	EXPECT_EQ(countOf(landings, FreshWaterFeature::Lake), kSuggestedSiteCount - kMaximumSitesOfOneKind);
}

// A forest in the south and grassland in the north, whose tiles come first where all else is equal.
TEST(LandingSearch, SuggestsTheRicherGroundAndTheBiomeAskedFor) {
	const auto world = riversWestLakesEast(false);
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		if (middleOf(*world, tile).z < 0.0 && !isWaterTile(*world, tile)) {
			world->data.biome[tile] = static_cast<std::uint8_t>(Biome::TemperateDeciduousForest);
		}
	}
	const PlanetGround	ground = groundOf(world);
	constexpr auto		kForest = static_cast<std::size_t>(Biome::TemperateDeciduousForest);
	BiomeProvisionTable equal = provisions();
	equal[kForest] = equal[static_cast<std::size_t>(Biome::TemperateGrassland)];
	BiomeProvisionTable ample = equal;
	ample[kForest] = {kAmpleFoodSourcesPerSquareKilometer, kAmpleWoodSourcesPerSquareKilometer};

	SuggestedSiteQuery one;
	one.maximumSites = 1;
	const auto firstOf = [&](const BiomeProvisionTable& table, const SuggestedSiteQuery& query) {
		return findSuggestedLandings(ground, table, query).at(0);
	};
	const Landing plain = firstOf(equal, one);
	const Landing richer = firstOf(ample, one);
	const Landing askedFor = firstOf(equal, quickStartSiteQuery());
	EXPECT_EQ(static_cast<Biome>(world->data.biome[plain.tile]), Biome::TemperateGrassland);
	EXPECT_EQ(static_cast<Biome>(world->data.biome[richer.tile]), Biome::TemperateDeciduousForest);
	EXPECT_EQ(richer.assessment.habitabilityScore, plain.assessment.habitabilityScore + 1);
	EXPECT_EQ(static_cast<Biome>(world->data.biome[askedFor.tile]), Biome::TemperateDeciduousForest);
	EXPECT_EQ(askedFor.assessment.habitabilityScore, plain.assessment.habitabilityScore);

	// The best of the other biome comes before the second forest.
	SuggestedSiteQuery two;
	two.maximumSites = 2;
	const std::vector<Landing> varied = findSuggestedLandings(ground, ample, two);
	ASSERT_EQ(varied.size(), 2U);
	EXPECT_EQ(static_cast<Biome>(world->data.biome[varied[1].tile]), Biome::TemperateGrassland);
}

TEST(LandingSearch, SuggestsNothingWithoutWoodPastFortyFiveDegreesOrOnceStopped) {
	const PlanetGround	ground = groundOf(riversWestLakesEast(true));
	BiomeProvisionTable noWood = provisions();
	for (BiomeProvisions& biome : noWood) {
		biome.woodSourcesPerSquareKilometer = 0.0F;
	}
	EXPECT_TRUE(findSuggestedLandings(ground, noWood, {}).empty());

	const auto far = test_support::grasslandWorld({});
	test_support::carveRiver(*far, tileAt(*far, 52.0, -10.0), tileAt(*far, 52.0, 20.0));
	const PlanetGround farWater = groundOf(far);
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
	EXPECT_TRUE(findSuggestedLandings(ground, provisions(), query).empty());
	EXPECT_EQ(checkpoints, 1);
}
