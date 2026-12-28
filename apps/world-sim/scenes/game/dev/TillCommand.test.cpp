#include "scenes/game/dev/TillCommand.h"

#include <construction/ConstructionPoints.test.h>
#include <ecs/SimulationChecksum.h>
#include <ecs/World.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>

#include <gtest/gtest.h>

namespace world_sim {
	namespace {

		TEST(TillCommandTest, TillsTheAreaAskedFor) {
			const auto run = [] {
				fields::FieldStore			  store(fields::test::kRules);
				fields::WorkedGround		  worked;
				const fields::FieldStore::Added added =
					store.add(construction::test::landingFrame(), {{0, 0}, {20'000, 0}, {20'000, 10'000}, {0, 10'000}}, 30'000);
				const fields::Field& field = *store.get(added.id);
				const auto			 tilled = [&](double squareMeters) {
					 return till(field, worked, store.config().strips, squareMeters);
				};
				EXPECT_NEAR(tilled(37.5).squareMeters, 37.5, 0.5);
				EXPECT_EQ(tilled(0.0).squareMeters, 0.0);
				const Tilled rest = tilled(1000.0);
				EXPECT_NEAR(rest.squareMeters, 162.5, 0.6);
				EXPECT_LE(rest.corners, 10U);
				EXPECT_EQ(tilled(1000.0).squareMeters, 0.0);
				return ecs::checksumOf(ecs::World(7), nullptr, &store, &worked);
			};
			EXPECT_EQ(run(), run());
		}

	} // namespace
} // namespace world_sim
