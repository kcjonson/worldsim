// A colonist walks round what stands at a pole, whichever way he comes, and can't stand at the pole itself.

#include "NavigationSystem.h"
#include "PlacedNothing.test.h"
#include "PlacedObstacleCollisionSystem.h"
#include "TimeSystem.h"

#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"

#include <ecs/EntityPosition.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>

#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/MadeUpGround.h>

#include <array>
#include <chrono>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace ecs {
	namespace {

		constexpr double kAwayMeters = 10.0;
		constexpr double kRockMeters = 0.9; // its narrowest

		class WalkRoundThePole : public ::testing::TestWithParam<std::tuple<double, bool>> {
		  protected:
			void SetUp() override {
				assets::AssetRegistry& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();
				ASSERT_GT(registry.loadDefinitionsFromFolder(
							  (test_support::repoRoot() / "assets" / "world" / "misc" / "PolarRock").string(), assets::AssetChecks::Game
						  ), 0U);
				ground.stand(pole.place(), 150.0);
				placeEveryChunk(ground.keeper());
				assets::PlacedEntity entity;
				entity.defName = isNorth ? "NorthPole" : "SouthPole";
				entity.offset = assets::ChunkOffset::of(pole);
				assets::AsyncChunkPlacementResult result{.coord = pole.chunk()};
				result.spatialIndex.insert(entity);
				executor.storeChunkResult(std::move(result));
				placeNothingElsewhere(executor, world::test::chunksAround(pole.chunk(), 2));

				world.registerSystem<TimeSystem>(testPlanetClock());
				nav = &world.registerSystem<NavigationSystem>();
				nav->setGround(&ground.keeper());
				nav->setPlacementData(&executor);
				collision = &world.registerSystem<PlacedObstacleCollisionSystem>();
				collision->setPlacementData(&executor);
				collision->setDetailSource(nav);
				colonist = world.createEntity();
				setPosition(world, colonist, at(0.0));
				world.addComponent<AgentRadius>(colonist, AgentRadius{});
				nav->finishPendingBuilds();
			}
			void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

			world::WorldPoint at(double turn) const { return pole + glm::dvec2(std::cos(turn), std::sin(turn)) * kAwayMeters; }

			std::optional<NavigationSystem::RouteAnswer> route(const world::WorldPoint& from, const world::WorldPoint& to) {
				const std::array			 goals{to};
				const nav::RouteTicket		 ticket = nav->requestRoute(from, goals, AgentRadius{}.radiusMeters);
				const auto					 giveUp = std::chrono::steady_clock::now() + std::chrono::minutes(1);
				while (std::chrono::steady_clock::now() < giveUp) {
					if (auto answer = nav->takeRouteAnswer(ticket)) {
						return answer;
					}
					nav->update(0.016F);
				}
				return std::nullopt;
			}

			bool									 isNorth = std::get<1>(GetParam());
			world::WorldGrid						 grid = world::WorldGrid::planet(std::get<0>(GetParam()) * worldgen::kEarthRadiusMeters).value();
			world::WorldGrid::Scope					 scope{grid};
			world::WorldPoint						 pole = world::test::pointAt({"", isNorth ? 90.0 : -90.0, 0.0});
			world::globe::test_support::MadeUpGround ground{grid.planet()};
			assets::PlacementExecutor				 executor{assets::AssetRegistry::Get()};
			World									 world;
			NavigationSystem*						 nav = nullptr;
			PlacedObstacleCollisionSystem*			 collision = nullptr;
			EntityID								 colonist = kInvalidEntity;
		};
		INSTANTIATE_TEST_SUITE_P(Poles, WalkRoundThePole, ::testing::Combine(::testing::Values(0.1, 1.0), ::testing::Bool()));

	} // namespace

	TEST_P(WalkRoundThePole, EveryWayAcrossGoesRoundIt) {
		for (int way = 0; way < 8; ++way) {
			const double turn = way * std::numbers::pi / 4.0;
			const auto	 answer = route(at(turn), at(turn + std::numbers::pi));
			ASSERT_TRUE(answer.has_value());
			ASSERT_EQ(answer->outcome, nav::RouteOutcome::Routed) << way;
			EXPECT_GT(answer->lengthMeters, 2.0 * kAwayMeters);
			EXPECT_LT(answer->lengthMeters, 2.0 * kAwayMeters + 1.0);
			for (std::size_t step = 1; step < answer->waypoints.size(); ++step) {
				const world::WorldPoint& from = answer->waypoints[step - 1];
				const glm::dvec2		 leg = world::offsetExact(from, answer->waypoints[step]);
				for (double along = 0.0; along <= 1.0; along += 0.01) {
					ASSERT_GT(world::distanceMeters(from + leg * along, pole), kRockMeters);
				}
			}
		}
	}

	TEST_P(WalkRoundThePole, NobodyStandsAtThePole) {
		const float radius = AgentRadius{}.radiusMeters;
		EXPECT_FALSE(nav->discFitsAt(pole, radius));
		const std::optional<world::WorldPoint> beside = nav->nearestPathablePoint(pole, radius);
		ASSERT_TRUE(beside.has_value());
		EXPECT_GT(world::distanceMeters(*beside, pole), kRockMeters + static_cast<double>(radius));
		EXPECT_LT(world::distanceMeters(*beside, pole), 1.5);

		setPosition(world, colonist, pole);
		collision->update(0.016F);
		EXPECT_GT(world::distanceMeters(world.getComponent<Location>(colonist)->point, pole), kRockMeters);
	}

} // namespace ecs
