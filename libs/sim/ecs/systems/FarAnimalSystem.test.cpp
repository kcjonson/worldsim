// Which animals are updated in turns, and that a turn takes one on by all the time since his last.

#include "FarAnimalSystem.h"
#include "MovementSystem.h"
#include "PhysicsSystem.h"
#include "TimeSystem.h"

#include "../World.h"
#include "../components/Colonist.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Task.h"
#include "../components/WildAnimal.h"

#include <ecs/EntityPosition.h>
#include <ecs/NearPlaces.test.h>
#include <ecs/RouteMeters.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <set>
#include <vector>

using ecs::test::kLanding;

namespace ecs {
	namespace {

		constexpr float	 kTick = static_cast<float>(ticks::kSeconds);
		constexpr double kCloseMeters = 0.02;

		struct Rig {
			Rig() {
				world.registerSystem<TimeSystem>(testPlanetClock());
				world.registerSystem<FarAnimalSystem>();
				world.registerSystem<MovementSystem>();
				world.registerSystem<PhysicsSystem>();
			}

			EntityID mover(glm::vec2 at) {
				const EntityID entity = world.createEntity();
				setPosition(world, entity, kLanding + at);
				world.addComponent<Velocity>(entity);
				world.addComponent<MovementTarget>(entity);
				return entity;
			}

			EntityID colonist(glm::vec2 at) {
				const EntityID entity = mover(at);
				world.addComponent<Colonist>(entity);
				world.addComponent<Task>(entity);
				return entity;
			}

			EntityID deer(glm::vec2 at, std::uint32_t number = 0) {
				const EntityID entity = mover(at);
				world.addComponent<WildAnimal>(entity, WildAnimal{.key = AnimalKey(kLanding.chunk(), 0, number)});
				return entity;
			}

			void walk(EntityID entity, const std::vector<glm::vec2>& corners, float speed) {
				auto* target = world.getComponent<MovementTarget>(entity);
				target->target = kLanding + corners.back();
				target->speed = speed;
				target->active = true;
				NavPath path;
				path.waypoints = test::pointsFromLanding(corners);
				path.valid = true;
				world.addComponent<NavPath>(entity, path);
			}

			glm::vec2 at(EntityID entity) { return world::offset(kLanding, placeOf(world, entity)); }
			bool	  isFar(EntityID entity) { return isFarAnimal(world, entity); }
			void	  play(std::uint32_t updates) {
				 for (std::uint32_t update = 0; update < updates; ++update) {
					 world.update(kTick);
				 }
			}

			World world;
		};

		class FarAnimalSystemTest : public ::testing::Test, protected Rig {};

		float distanceToLeg(glm::vec2 point, glm::vec2 from, glm::vec2 to) {
			const glm::vec2 along = to - from;
			const float		part = std::clamp(glm::dot(point - from, along) / glm::dot(along, along), 0.0F, 1.0F);
			return glm::distance(point, from + along * part);
		}

		TEST_F(FarAnimalSystemTest, OnlyAnimalsOutOfEverybodysReachAreFar) {
			const EntityID someone = colonist({0.0F, 0.0F});
			const EntityID near = deer({20.0F, 0.0F}, 1);
			const EntityID far = deer({100.0F, 0.0F}, 2);
			play(FarAnimalSystem::kTurnUpdates);
			EXPECT_FALSE(isFar(someone));
			EXPECT_FALSE(isFar(near));
			EXPECT_TRUE(isFar(far));
			EXPECT_EQ(stepOf(world, someone, kTick), kTick);
			EXPECT_EQ(stepOf(world, near, kTick), kTick);
		}

		// The turns are spread over the updates by the animals' keys, each his own every half second.
		TEST_F(FarAnimalSystemTest, EachHasOneTurnInHalfASecondForAllOfIt) {
			colonist({0.0F, 0.0F});
			std::vector<EntityID> herd;
			for (std::uint32_t number = 0; number < 40; ++number) {
				herd.push_back(deer({200.0F, static_cast<float>(number)}, number));
			}
			play(2 * FarAnimalSystem::kTurnUpdates);
			std::set<std::uint32_t>	   updatesWithTurns;
			std::vector<std::uint32_t> turns(herd.size(), 0);
			for (std::uint32_t update = 0; update < FarAnimalSystem::kTurnUpdates; ++update) {
				world.update(kTick);
				for (std::size_t index = 0; index < herd.size(); ++index) {
					if (const float step = stepOf(world, herd[index], kTick); step > 0.0F) {
						EXPECT_FLOAT_EQ(step, kTick * FarAnimalSystem::kTurnUpdates);
						++turns[index];
						updatesWithTurns.insert(update);
					}
				}
			}
			EXPECT_TRUE(std::ranges::all_of(turns, [](std::uint32_t count) { return count == 1; }));
			EXPECT_GE(updatesWithTurns.size(), 8U);
		}

		// By the key, so animals made in another order have the same turns.
		TEST_F(FarAnimalSystemTest, TurnsGoByTheKeyAndNotTheEntity) {
			colonist({0.0F, 0.0F});
			Rig other;
			other.colonist({0.0F, 0.0F});
			constexpr std::uint32_t kHerd = 20;
			std::vector<EntityID>	first(kHerd);
			std::vector<EntityID>	second(kHerd);
			for (std::uint32_t number = 0; number < kHerd; ++number) {
				first[number] = deer({200.0F, static_cast<float>(number)}, number);
				second[kHerd - 1 - number] = other.deer({200.0F, static_cast<float>(kHerd - 1 - number)}, kHerd - 1 - number);
			}
			for (std::uint32_t update = 0; update < 3 * FarAnimalSystem::kTurnUpdates; ++update) {
				world.update(kTick);
				other.world.update(kTick);
				for (std::uint32_t number = 0; number < kHerd; ++number) {
					EXPECT_EQ(stepOf(world, first[number], kTick), stepOf(other.world, second[number], kTick));
				}
			}
		}

		// The route goes round something as a wall does: his long steps end on it, and never cut across.
		TEST_F(FarAnimalSystemTest, ALongStepFollowsTheRouteRoundItsCorners) {
			colonist({0.0F, 0.0F});
			const std::vector<glm::vec2> corners{{103.0F, 0.0F}, {103.0F, 0.6F}, {100.0F, 0.6F}};
			const EntityID				 far = deer({100.0F, 0.0F});
			play(FarAnimalSystem::kTurnUpdates);
			ASSERT_TRUE(isFar(far));
			walk(far, corners, 1.4F);
			for (std::uint32_t update = 0; update < ticks::updatesFor(4.0); ++update) {
				world.update(kTick);
				const glm::vec2 now = at(far);
				float			off = distanceToLeg(now, {100.0F, 0.0F}, corners[0]);
				off = std::min(off, distanceToLeg(now, corners[0], corners[1]));
				off = std::min(off, distanceToLeg(now, corners[1], corners[2]));
				ASSERT_LT(off, 0.01F) << now.x << ", " << now.y;
			}
			EXPECT_GT(at(far).y, 0.55F) << "he is past the corners";
		}

		// He walks as far as one updated every time does, and is where that one would be when he comes near.
		TEST_F(FarAnimalSystemTest, HeIsUpToDateWhenHeComesNear) {
			colonist({0.0F, 0.0F});
			const EntityID far = deer({80.0F, 0.0F});
			play(FarAnimalSystem::kTurnUpdates);
			ASSERT_TRUE(isFar(far));
			const float	  from = at(far).x;
			std::uint32_t updates = 0;
			walk(far, {{0.0F, 0.0F}}, 4.0F);
			const std::uint64_t lastTurn = world.getComponent<WildAnimal>(far)->steppedAt;
			while (isFar(far) && updates < 1000) {
				world.update(kTick);
				++updates;
			}
			ASSERT_FALSE(isFar(far));
			EXPECT_GT(at(far).x, kDefaultSightRadius) << "still out of sight";
			const float seconds = kTick * static_cast<float>(world.updateNumber() - lastTurn);
			EXPECT_NEAR(from - at(far).x, 4.0F * seconds, kCloseMeters);
			const float before = at(far).x;
			world.update(kTick);
			EXPECT_NEAR(before - at(far).x, 4.0F * kTick, kCloseMeters);
		}

		TEST_F(FarAnimalSystemTest, OneSomebodyGoesAfterIsUpdatedEveryTime) {
			const EntityID hunter = colonist({0.0F, 0.0F});
			const EntityID far = deer({200.0F, 0.0F});
			play(FarAnimalSystem::kTurnUpdates);
			ASSERT_TRUE(isFar(far));
			world.getComponent<Task>(hunter)->chain.target.identity = MoverKey{.entity = far};
			for (std::uint32_t update = 0; update < 2 * FarAnimalSystem::kTurnUpdates; ++update) {
				world.update(kTick);
				EXPECT_FALSE(isFar(far));
				EXPECT_GT(stepOf(world, far, kTick), 0.0F);
			}
			world.getComponent<Task>(hunter)->chain.target = {};
			play(FarAnimalSystem::kTurnUpdates);
			EXPECT_TRUE(isFar(far));
		}

	} // namespace
} // namespace ecs
