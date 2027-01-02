#include "scenes/game/dev/TillCommand.h"

#include <construction/ConstructionPoints.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/World.h>
#include <ecs/systems/CropSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <fields/FieldConfig.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>

#include <gtest/gtest.h>

namespace world_sim {
	namespace {

		TEST(TillCommandTest, TillsTheAreaAskedFor) {
			const fields::Field field{
				.frame = construction::test::landingFrame(),
				.ring = {{0, 0}, {20'000, 0}, {20'000, 10'000}, {0, 10'000}},
				.rowMillidegrees = 30'000,
				.entity = 7,
			};
			fields::WorkedGround worked;
			const auto			 tilled = [&](double squareMeters) {
				 return till(field, worked, {}, squareMeters);
			};
			EXPECT_NEAR(tilled(37.5).squareMeters, 37.5, 0.05);
			EXPECT_EQ(tilled(0.0).squareMeters, 0.0);
			const Tilled rest = tilled(1000.0);
			EXPECT_NEAR(rest.squareMeters, 162.5, 0.6);
			EXPECT_LE(rest.corners, 10U);
			EXPECT_EQ(tilled(1000.0).squareMeters, 0.0);
		}

		TEST(TillCommandTest, SowsTheAreaAskedForOfWhatIsTilled) {
			const fields::Field field{
				.frame = construction::test::landingFrame(),
				.ring = {{0, 0}, {20'000, 0}, {20'000, 10'000}, {0, 10'000}},
				.rowMillidegrees = 30'000,
				.crop = 3,
				.entity = 7,
			};
			fields::FieldStore	 store(fields::test::kRules);
			fields::WorkedGround worked;
			ecs::World			 world;
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			auto& crops = world.registerSystem<ecs::CropSystem>();
			crops.setFields(&store, &worked);
			const auto sown = [&](double squareMeters) { return sow(field, worked, crops, {}, squareMeters); };
			EXPECT_EQ(sown(10.0).planting, fields::kInvalidPlanting) << "nothing is tilled";
			EXPECT_TRUE(crops.plantings().all().empty());

			const double tilled = till(field, worked, {}, 60.0).squareMeters;
			const Sown	 part = sown(25.5);
			EXPECT_NEAR(part.squareMeters, 25.5, 0.05);
			const Sown rest = sown(1000.0);
			EXPECT_NEAR(rest.squareMeters, tilled - part.squareMeters, 0.3);
			EXPECT_EQ(rest.planting, part.planting) << "one field, one crop, one day";
			ASSERT_EQ(crops.plantings().all().size(), 1U);
			double onTheGround = 0.0;
			for (const fields::GroundPatch& patch : worked.patches()) {
				for (const geometry::RegionPolygon& piece : patch.ground) {
					onTheGround += patch.use.planting == part.planting ? geometry::regionAreaSquareMeters(piece) : 0.0;
				}
			}
			EXPECT_NEAR(onTheGround, tilled, 0.3);
		}

		TEST(TillCommandTest, TheLastStripStopsByAreaAndNotByLength) {
			const fields::Field triangle{
				.frame = construction::test::landingFrame(), .ring = {{0, 0}, {10'000, 0}, {10'000, 1000}}, .rowMillidegrees = 0, .entity = 7
			};
			fields::WorkedGround worked;
			EXPECT_NEAR(till(triangle, worked, {}, 2.5).squareMeters, 2.5, 0.05);
		}

		TEST(TillCommandTest, TillsUpToAThinNeck) {
			const fields::Field necked{
				.frame = construction::test::landingFrame(),
				.ring = {{0, 0}, {200, 0}, {200, 500}, {9000, 500}, {9000, 0}, {10'000, 0}, {10'000, 1000}, {9000, 1000}, {9000, 505}, {200, 505}, {200, 1000}, {0, 1000}},
				.rowMillidegrees = 0,
				.entity = 7,
			};
			fields::WorkedGround worked;
			EXPECT_NEAR(till(necked, worked, {}, 0.1).squareMeters, 0.1, 0.002);
		}

		// Past the square lies a neck 5 mm wide with a small end. Stopped at the square, both come with it, and stopped
		// further on the end is left, so the area goes down as the stop moves on.
		TEST(TillCommandTest, TillsNearlyTheAreaAskedForWhereItGoesDownAsTheStopMovesOn) {
			const fields::Field necked{
				.frame = construction::test::landingFrame(),
				.ring = {{0, 0}, {1000, 0}, {1000, 500}, {9800, 500}, {9800, 0}, {9900, 0}, {9900, 1000}, {9800, 1000}, {9800, 505}, {1000, 505}, {1000, 1000}, {0, 1000}},
				.rowMillidegrees = 0,
				.entity = 7,
			};
			for (const double amount : {0.3, 0.9, 0.99, 1.02, 1.05, 1.08, 1.1, 1.12, 1.14}) {
				SCOPED_TRACE(amount);
				fields::WorkedGround worked;
				const double		 done = till(necked, worked, {}, amount).squareMeters;
				EXPECT_NEAR(done, amount, 0.085); // half of what comes with the square, and of the least stretch
				double onTheGround = 0.0;
				for (const geometry::RegionPolygon& piece : worked.patches().front().ground) {
					onTheGround += geometry::regionAreaSquareMeters(piece);
				}
				EXPECT_NEAR(onTheGround, done, 0.001);
			}
		}

	} // namespace
} // namespace world_sim
