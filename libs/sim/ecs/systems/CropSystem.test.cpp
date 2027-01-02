#include "CropSystem.h"

#include "TimeSystem.h"
#include "WeatherSystem.h"

#include "../SimulationChecksum.h"
#include "../TestClimate.test.h"
#include "../TestPlanet.test.h"
#include "../TestPlanetClock.test.h"
#include "../World.h"

#include <assets/AssetRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <fields/CropGrowth.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/orbit/PlanetOrbit.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace ecs {
	namespace {

		using fields::GroundState;
		using fields::PlantingId;
		using test::planetAt;

		constexpr double kDay = kSimulationSecondsPerGameDay;
		// At 12 C a day adds 12 degree-days to either on a planet with Earth's year, give or take a hundredth.
		constexpr const char* kQuick = "Test_Quick"; // Ripe in 6 such days, holds 3, and is gone in the third after
		constexpr const char* kSlow = "Test_Slow";	 // not Ripe in 60

		std::uint32_t defineGrower(const char* name, float firstStage, float ripe) {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition plant;
			plant.defName = name;
			plant.ageClasses = {{.name = "Young"}, {.name = "Ripe"}, {.name = "PastRipe"}};
			plant.cultivation = assets::Cultivation{
				.baseC = 0.0F,
				.ceilingC = 30.0F,
				.stages = {{.ageClass = 0, .degreeDays = firstStage}, {.ageClass = 1, .degreeDays = ripe - firstStage}},
				.ripe = 1,
				.pastRipe = 2,
				.holdsDays = 3.0F,
				.lossPerDay = 0.4F,
			};
			registry.registerTestDefinition(std::move(plant));
			return registry.getDefNameId(name);
		}

		// A world where things are sown by hand, and time is skipped.
		struct Farm {
			fields::FieldStore	 store{fields::test::kRules};
			fields::WorkedGround worked;
			World				 world;
			TimeSystem&			 time;
			CropSystem&			 crops;

			Farm(const std::shared_ptr<const worldgen::GeneratedWorld>& planet, TimeSystem::Args clock)
				: time(world.registerSystem<TimeSystem>(std::move(clock))),
				  crops(world.registerSystem<CropSystem>()) {
				world.registerSystem<WeatherSystem>(planet);
				crops.setFields(&store, &worked);
			}

			// Ten square metres in rows of its own, sown today.
			PlantingId sow(EntityID entity, std::uint32_t crop) {
				const auto			number = static_cast<std::int64_t>(entity);
				const fields::Field field{
					.frame = construction::test::landingFrame(),
					.ring = {{0, number * 2000}, {10'000, number * 2000}, {10'000, number * 2000 + 1000}, {0, number * 2000 + 1000}},
					.rowMillidegrees = static_cast<std::int32_t>(number),
					.crop = crop,
					.entity = entity,
				};
				const std::vector<geometry::RegionPolygon> ground{{{{0, 0}, {10'000, 0}, {10'000, 1000}, {0, 1000}}, {}}};
				worked.join(fields::axesOf(field), ground);
				return crops.sow(field, ground);
			}

			void skip(int days) { time.skipTime(days * time.gameDaySeconds()); }
			void step(int updates) {
				for (int update = 0; update < updates; ++update) {
					crops.update(0.0F);
				}
			}

			[[nodiscard]] double squareMeters(GroundState state) const {
				double area = 0.0;
				for (const fields::GroundPatch& patch : worked.patches()) {
					for (const geometry::RegionPolygon& polygon : patch.ground) {
						area += patch.use.state == state ? geometry::regionAreaSquareMeters(polygon) : 0.0;
					}
				}
				return area;
			}
		};

		class CropSystemTest : public ::testing::Test {
		  protected:
			void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

			std::uint32_t quick = defineGrower(kQuick, 30.0F, 65.0F);
			std::uint32_t slow = defineGrower(kSlow, 400.0F, 3000.0F);
		};

		std::shared_ptr<const worldgen::PlanetOrbit> orbitWithASunThatStandsStill() {
			worldgen::PlanetOrbit settled = *testPlanetOrbit(kDay);
			worldgen::applyActualSpin(settled, 1.0, 0.0);
			return std::make_shared<const worldgen::PlanetOrbit>(std::move(settled));
		}

	} // namespace

	// Without it a crop grows on the day it is sown, a short year has no time for one, nothing grows where the sun stands still,
	// or what was never cut stands for good.
	TEST_F(CropSystemTest, EachStageComesOnItsDayAndTheLastLeavesWorkedGround) {
		struct Case {
			const char*									 name;
			std::shared_ptr<const worldgen::PlanetOrbit> orbit;
			std::vector<std::size_t>					 begun; // stages, after one day, two, and so on
			std::vector<double>							 left;	// of the yield, on the same days
		};
		const std::array<Case, 3> cases{{
			{"a year like Earth's",
			 testPlanetOrbit(kDay),
			 {0, 0, 0, 1, 1, 1, 2, 2, 2, 2, 2, 2},
			 {1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 0.6, 0.2}},
			{"a third as many days in the year", testPlanetOrbit(3.0 * kDay), {0, 1, 2, 2, 2}, {1.0, 1.0, 1.0, 1.0, 1.0}},
			{"a sun that stands still",
			 orbitWithASunThatStandsStill(),
			 {0, 0, 0, 1, 1, 1, 2, 2, 2, 2, 2, 2},
			 {1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 0.6, 0.2}},
		}};
		const auto planet = planetAt(120, 0);
		for (const Case& each : cases) {
			SCOPED_TRACE(each.name);
			Farm				farm(planet, testPlanetClockOn(each.orbit));
			const PlantingId	id = farm.sow(7, quick);
			const auto&			crop = *assets::AssetRegistry::Get().getDefinitionById(quick)->cultivation;
			for (std::size_t day = 0; day < each.begun.size(); ++day) {
				SCOPED_TRACE(day + 1);
				farm.skip(1);
				farm.step(1);
				const fields::Planting* planting = farm.crops.plantings().get(id);
				ASSERT_NE(planting, nullptr);
				EXPECT_EQ(fields::stagesBegun(crop, planting->growth.degreeDays), each.begun[day]);
				EXPECT_EQ(fields::isRipe(crop, planting->growth.degreeDays), each.begun[day] == 2U);
				EXPECT_NEAR(fields::yieldLeft(crop, planting->growth, farm.crops.pace()), each.left[day], 0.01);
			}
			farm.skip(1);
			farm.step(2); // the day, and then the end
			EXPECT_TRUE(farm.crops.plantings().all().empty());
			EXPECT_NEAR(farm.squareMeters(GroundState::Worked), 10.0, 1.0e-6);
			EXPECT_EQ(farm.squareMeters(GroundState::Sown), 0.0);
		}
	}

	// Without it a game that skips time is another than the one that plays through it: each day's mean, or the order plantings end in.
	TEST_F(CropSystemTest, SixtyDaysSkippedAtOnceAreSixtySingleDays) {
		const auto planet = planetAt(120, 150);
		const auto playedBy = [&](int daysAtOnce) {
			Farm			 farm(planet, testPlanetClock());
			const PlantingId later = farm.sow(7, quick);
			const PlantingId sooner = farm.sow(8, quick);
			farm.crops.setGrowth(later, {.degreeDays = 72.0});
			farm.crops.setGrowth(sooner, {.degreeDays = 72.0, .daysSinceRipe = 4.0});
			// Enough of them that one update can't take them all through sixty days.
			for (EntityID entity = 9; entity < 19; ++entity) {
				farm.sow(entity, slow);
			}
			for (int day = 0; day < 60; day += daysAtOnce) {
				farm.skip(daysAtOnce);
				farm.step(1);
				EXPECT_EQ(farm.crops.lastDayPassed() < 60, daysAtOnce == 60 || day < 59);
				farm.step(10);
			}
			EXPECT_EQ(farm.crops.lastDayPassed(), 60);
			EXPECT_EQ(farm.crops.plantings().all().size(), 10U);
			EXPECT_GT(farm.crops.plantings().all().front().growth.degreeDays, 0.0);
			return checksumOf(farm.world, nullptr, &farm.store, &farm.worked);
		};
		const SimulationChecksum single = playedBy(1);
		const SimulationChecksum atOnce = playedBy(60);
		EXPECT_EQ(atOnce.of(ChecksumPart::Fields), single.of(ChecksumPart::Fields));
		EXPECT_EQ(atOnce.of(ChecksumPart::Ground), single.of(ChecksumPart::Ground));
	}

	// Without it a cold spell takes back what a crop has grown, or kills it, which only frost is to do.
	TEST_F(CropSystemTest, ColdStopsGrowthAndLosesNone) {
		Farm				 farm(planetAt(-50, 0), testPlanetClock());
		const PlantingId	 id = farm.sow(7, quick);
		const fields::Growth half{.degreeDays = 40.0};
		farm.crops.setGrowth(id, half);
		farm.skip(50);
		farm.step(2);
		EXPECT_EQ(farm.crops.lastDayPassed(), 50);
		ASSERT_NE(farm.crops.plantings().get(id), nullptr);
		EXPECT_EQ(farm.crops.plantings().get(id)->growth, half);
	}

	// Without it all that was sown on one day dies back in one update, a hitch, or a day passes over some of them in between.
	TEST_F(CropSystemTest, PlantingsEndOneAnUpdateAndNoDayPassesUntilAllHave) {
		Farm farm(planetAt(120, 0), testPlanetClock());
		for (const EntityID entity : {7U, 8U, 9U}) {
			farm.crops.setGrowth(farm.sow(entity, quick), {.degreeDays = 72.0, .daysSinceRipe = 5.0});
		}
		const PlantingId growing = farm.sow(10, slow);
		farm.skip(3); // the day they were sown on, the one they end after, and one more
		farm.step(1);
		EXPECT_EQ(farm.crops.lastDayPassed(), 2);
		const auto& crop = *assets::AssetRegistry::Get().getDefinitionById(quick)->cultivation;
		for (std::size_t ended = 0; ended < 3; ++ended) {
			ASSERT_EQ(farm.crops.plantings().all().size(), 4U - ended);
			const fields::Planting& next = farm.crops.plantings().all().front();
			EXPECT_EQ(fields::yieldLeft(crop, next.growth, farm.crops.pace()), 0.0) << "waiting its turn, it has nothing to give";
			const std::int64_t last = farm.crops.lastDayPassed();
			farm.step(1);
			EXPECT_NEAR(farm.squareMeters(GroundState::Worked), 10.0 * static_cast<double>(ended + 1), 1.0e-6);
			EXPECT_EQ(farm.crops.lastDayPassed(), last);
		}
		farm.step(1);
		EXPECT_EQ(farm.crops.lastDayPassed(), 3);
		ASSERT_EQ(farm.crops.plantings().all().size(), 1U);
		EXPECT_EQ(farm.crops.plantings().all().front().id, growing);
	}

	// Without it what stood in a field when it was removed stands there for good.
	TEST_F(CropSystemTest, ARemovedFieldsPlantingGrowsOnAndEnds) {
		Farm					  farm(planetAt(120, 0), testPlanetClock());
		const fields::FieldStore::Added added =
			farm.store.add(construction::test::landingFrame(), {{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}}, 0);
		ASSERT_EQ(added.refusal, "");
		ASSERT_EQ(farm.store.setCrop(added.id, quick), "");
		farm.store.setEntity(added.id, farm.world.createEntity());
		const std::vector<geometry::RegionPolygon> ground{{{{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}}, {}}};
		farm.worked.join(fields::axesOf(*farm.store.get(added.id)), ground);
		const PlantingId id = farm.crops.sow(*farm.store.get(added.id), ground);
		ASSERT_EQ(farm.store.remove(added.id), "");
		farm.skip(3);
		farm.step(1);
		ASSERT_NE(farm.crops.plantings().get(id), nullptr);
		EXPECT_GT(farm.crops.plantings().get(id)->growth.degreeDays, 20.0);
		farm.skip(20);
		farm.step(3);
		EXPECT_TRUE(farm.crops.plantings().all().empty());
		EXPECT_NEAR(farm.squareMeters(GroundState::Worked), 16.0, 1.0e-6);
	}

	// Without it crops ripen inside a house, what stands beside it goes with them, or all of it goes in one update.
	TEST_F(CropSystemTest, WhatStandsUnderAFloorEndsOnePatchAnUpdateAndTheRestStands) {
		Farm			 farm(planetAt(120, 0), testPlanetClock());
		const PlantingId covered = farm.sow(1, quick);
		const PlantingId halfCovered = farm.sow(2, quick);
		const PlantingId beside = farm.sow(3, quick);
		const auto		 sownHalf = std::ranges::find(farm.worked.patches(), fields::GroundUse{GroundState::Sown, halfCovered}, &fields::GroundPatch::use);
		ASSERT_NE(sownHalf, farm.worked.patches().end());
		const fields::RowAxes rows = sownHalf->rows;
		const std::vector<geometry::RegionPolygon> lastMeter{{{{9000, 0}, {10'000, 0}, {10'000, 1000}, {9000, 1000}}, {}}};
		EXPECT_EQ(farm.crops.reap(halfCovered, rows, lastMeter, 0.5), 0U);
		const std::int64_t owed = farm.crops.plantings().get(halfCovered)->owed;
		ASSERT_GT(owed, 0);

		// Each is ten metres by one; this takes the first whole and half the second's width.
		farm.crops.endUnder(construction::test::landingFrame(), {{{-1000, 1000}, {11'000, 1000}, {11'000, 4500}, {-1000, 4500}}, {}});
		EXPECT_NEAR(farm.squareMeters(GroundState::Sown), 29.0, 0.01);
		farm.step(1);
		EXPECT_NEAR(farm.squareMeters(GroundState::Sown), 19.0, 0.01);
		EXPECT_EQ(farm.crops.plantings().get(covered), nullptr);
		farm.step(2);
		EXPECT_NEAR(farm.worked.squareMetersSown(halfCovered), 4.5, 0.01);
		EXPECT_NEAR(farm.worked.squareMetersSown(beside), 10.0, 0.01);
		EXPECT_NEAR(farm.squareMeters(GroundState::Worked), 15.5, 0.01);
		ASSERT_NE(farm.crops.plantings().get(halfCovered), nullptr);
		EXPECT_EQ(farm.crops.plantings().get(halfCovered)->owed, owed);
		EXPECT_TRUE(farm.crops.floors().empty());
	}

} // namespace ecs
