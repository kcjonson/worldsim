// Animals too far from every colonist to be seen are updated in turns (docs/technical/far-simulation.md 3.1), in a whole game.

#include "ForestGame.test.h"
#include "HeadlessGame.h"
#include "MadeUpWork.h"

#include <ecs/EntityPosition.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Task.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/systems/FarAnimalSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ticks/Tick.h>
#include <world/coordinates/WorldPoint.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace {

	using namespace world_sim;

	// Out to 70 m, so that they stand on both sides of where sight ends.
	constexpr std::size_t kDeer = 80;
	constexpr double	  kFrameSeconds = 1.0 / 60.0;
	// The fastest a deer goes, on the quickest ground.
	constexpr double kMostMetersPerSecond = 15.0;

	class FarAnimalsTest : public ::testing::TestWithParam<ecs::GameSpeed> {};

	// Each frame's updates together, as the game runs them: at 10x three or more.
	TEST_P(FarAnimalsTest, OneComingNearIsUpToDateAndHasNotJumped) {
		const GameData data;
		HeadlessGame   game(world_sim::testing::forestGame(data));
		ASSERT_EQ(giveWork(game, {.colonists = 3, .deer = kDeer}), "");
		ecs::World&			  entities = game.entities();
		const auto&			  navigation = entities.getSystem<ecs::NavigationSystem>();
		struct Before {
			world::WorldPoint point;
			bool			  isFar = false;
		};
		std::map<ecs::EntityID, Before> before;
		std::size_t						cameNear = 0;
		std::size_t						farFrames = 0;
		std::size_t						farWalks = 0;
		std::size_t						played = 0;
		entities.getSystem<ecs::TimeSystem>().setSpeed(GetParam());
		while (played < ticks::updatesFor(150.0)) {
			const int updates = game.frame(kFrameSeconds);
			played += static_cast<std::size_t>(updates);
			if (updates == 0) {
				continue;
			}
			std::vector<std::pair<world::WorldPoint, double>> people;
			for (const auto [person, colonist, memory] : entities.view<ecs::Colonist, ecs::Memory>()) {
				people.emplace_back(ecs::placeOf(entities, person), static_cast<double>(memory.sightRadius));
			}
			for (const auto [deer, animal] : entities.view<ecs::WildAnimal>()) {
				const world::WorldPoint now = ecs::placeOf(entities, deer);
				if (animal.isFar) {
					++farFrames;
					for (const auto& [person, sight] : people) {
						ASSERT_GT(world::distanceMeters(person, now), sight) << "a far animal can be seen";
					}
				}
				if (const auto known = before.find(deer); known != before.end()) {
					const bool	 wasFar = known->second.isFar;
					const double walked = world::distanceMeters(known->second.point, now);
					// A far one takes half a second at once; one who can be seen, only what was played.
					const double seconds = ticks::kSeconds * (updates + (wasFar ? ecs::FarAnimalSystem::kTurnUpdates : 0));
					ASSERT_LE(walked, kMostMetersPerSecond * seconds + 0.5) << "he jumped";
					farWalks += wasFar && walked > 0.1 ? 1 : 0;
					if (wasFar && !animal.isFar) {
						++cameNear;
						// On ground he can stand on: not in a tree, a wall, or water.
						const auto clear = navigation.nearestPathablePoint(now);
						ASSERT_TRUE(clear.has_value());
						EXPECT_LT(world::distanceMeters(*clear, now), 0.05);
					}
				}
				before[deer] = {.point = now, .isFar = animal.isFar};
			}
		}
		EXPECT_GT(farFrames, 0U);
		EXPECT_GT(farWalks, 0U) << "they go on walking while nobody is near";
		EXPECT_GT(cameNear, 0U);
	}

	INSTANTIATE_TEST_SUITE_P(
		Speeds,
		FarAnimalsTest,
		::testing::Values(ecs::GameSpeed::Normal, ecs::GameSpeed::VeryFast),
		[](const auto& speed) { return std::string(speed.param == ecs::GameSpeed::Normal ? "Normal" : "TenTimes"); }
	);

	TEST(FarAnimalsGameTest, TheSameStartPlaysTheSameTwice) {
		const GameData data;
		const auto	   prepare = [](HeadlessGame& game) { ASSERT_EQ(giveWork(game, {.colonists = 2, .deer = kDeer}), ""); };
		const auto	   first = playThrough(world_sim::testing::forestGame(data), ticks::updatesFor(30.0), prepare);
		const auto	   second = playThrough(world_sim::testing::forestGame(data), ticks::updatesFor(30.0), prepare);
		EXPECT_EQ(first.sums, second.sums);
	}

} // namespace
