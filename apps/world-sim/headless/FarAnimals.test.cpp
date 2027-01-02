// Animals too far from every colonist to be seen are updated in turns (docs/technical/far-simulation.md 3.1), in a whole game.

#include "ForestGame.test.h"
#include "HeadlessGame.h"
#include "MadeUpWork.h"

#include <ecs/EntityPosition.h>
#include <ecs/components/Action.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Movement.h>
#include <ecs/components/NavPath.h>
#include <ecs/components/Task.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/systems/FarAnimalSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ticks/Tick.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

	using namespace world_sim;

	// Out to 70 m, so that they stand on both sides of where sight ends.
	constexpr std::size_t kDeer = 80;
	constexpr double	  kFrameSeconds = 1.0 / 60.0;
	// The quickest ground, and the most that other bodies push one in a frame.
	constexpr double kFastestGround = 1.25;
	constexpr double kPushedMeters = 0.3;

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
					const double speed = static_cast<double>(entities.getComponent<ecs::MovementTarget>(deer)->speed);
					ASSERT_LE(walked, speed * kFastestGround * seconds + kPushedMeters) << "he jumped";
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

	// A storage container set down on the way of each that walks, nearer and farther ahead: he goes round it, by the route he
	// has and by one answered while it wasn't his turn.
	TEST(FarAnimalsGameTest, TheyWalkIntoNothingSetDownOnTheirWay) {
		const GameData data;
		HeadlessGame   game(world_sim::testing::forestGame(data));
		ASSERT_EQ(giveWork(game, {.colonists = 1, .deer = kDeer}), "");
		ecs::World& entities = game.entities();
		const auto& navigation = entities.getSystem<ecs::NavigationSystem>();
		std::size_t putDown = 0;
		for (std::uint32_t update = 0; update < ticks::updatesFor(120.0); ++update) {
			game.step();
			std::vector<std::pair<ecs::EntityID, world::WorldPoint>> walking;
			for (const auto [deer, animal, path, target] : entities.view<ecs::WildAnimal, ecs::NavPath, ecs::MovementTarget>()) {
				if (!animal.isFar) {
					continue;
				}
				const world::WorldPoint now = ecs::placeOf(entities, deer);
				if (navigation.inSimArea(now)) {
					const auto clear = navigation.nearestPathablePoint(now);
					ASSERT_TRUE(clear.has_value());
					ASSERT_LT(world::distanceMeters(*clear, now), 0.05) << "he walked into something";
				}
				if (target.active && path.valid && !path.done()) {
					const glm::vec2 way = world::offset(now, path.waypoints[path.current]);
					const float		ahead = 1.2F + 0.3F * static_cast<float>(putDown % 6);
					if (glm::length(way) > ahead) {
						walking.emplace_back(deer, now + way * (ahead / glm::length(way)));
					}
				}
			}
			if (update % 10 != 0 || walking.empty()) {
				continue;
			}
			const world::WorldPoint at = walking[update / 10 % walking.size()].second;
			if (!game.items().refusalAt("StorageBox", at, 0, ecs::kInvalidEntity, PlacementSystem::PlacementRules::Dev)) {
				game.items().spawnEntity("StorageBox", at, 0);
				++putDown;
			}
		}
		EXPECT_GE(putDown, 30U);
	}

	// What goes by seconds goes by all of them: how long since he decided, and how far an action has got.
	TEST(FarAnimalsGameTest, NoTimeIsLostOrCountedTwice) {
		const GameData data;
		HeadlessGame   game(world_sim::testing::forestGame(data));
		ASSERT_EQ(giveWork(game, {.colonists = 1, .deer = kDeer}), "");
		ecs::World& entities = game.entities();
		struct Seen {
			std::uint32_t sinceDecision = 0;
			float elapsed = 0.0F;
			bool  isFar = false;
		};
		constexpr float				  kTurn = ticks::kSeconds * static_cast<float>(ecs::FarAnimalSystem::kTurnUpdates);
		std::map<ecs::EntityID, Seen> before;
		std::size_t					  timers = 0;
		std::size_t					  actions = 0;
		for (std::uint32_t update = 0; update < ticks::updatesFor(60.0); ++update) {
			game.step();
			for (const auto [deer, animal, task, action] : entities.view<ecs::WildAnimal, ecs::Task, ecs::Action>()) {
				const Seen now{.sinceDecision = task.updatesSinceDecision, .elapsed = action.elapsed, .isFar = animal.isFar};
				const Seen was = before[deer];
				before[deer] = now;
				if (!was.isFar || !now.isFar) {
					continue;
				}
				if (was.sinceDecision > 0 && now.sinceDecision > was.sinceDecision) {
					EXPECT_EQ(now.sinceDecision - was.sinceDecision, ecs::FarAnimalSystem::kTurnUpdates);
					++timers;
				}
				if (now.elapsed > was.elapsed && now.elapsed < action.duration) {
					EXPECT_NEAR(now.elapsed - was.elapsed, kTurn * ecs::kClockRate, 0.1F);
					++actions;
				}
			}
		}
		EXPECT_GT(timers, 100U);
		EXPECT_GT(actions, 10U);
	}

	TEST(FarAnimalsGameTest, TheSameStartPlaysTheSameTwice) {
		const GameData data;
		const auto	   prepare = [](HeadlessGame& game) { ASSERT_EQ(giveWork(game, {.colonists = 2, .deer = kDeer}), ""); };
		const auto	   first = playThrough(world_sim::testing::forestGame(data), ticks::updatesFor(30.0), prepare);
		const auto	   second = playThrough(world_sim::testing::forestGame(data), ticks::updatesFor(30.0), prepare);
		EXPECT_EQ(first.sums, second.sums);
	}

} // namespace
