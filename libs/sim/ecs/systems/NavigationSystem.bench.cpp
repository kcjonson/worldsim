// NavigationSystem through its public API on a synthetic field of placed obstacles, 1.5 km square, at the place the tests
// run at (WORLD_TEST_PLACE): a meandering 8 m river across the middle, and a colony about 50 m north of it. The obstacles
// stand at the game's density: one every ~3.5 m (about 80 per 1,000 m2), each sapling, mature or veteran by the oak's
// weights (0.15, 0.6, 0.25) with that class's collision rect (half extents 0.125, 0.225, 0.36 m).
// WORLDSIM_BENCH_FOREST=sparse runs a sparser field: one every ~5.2 m, all with a 0.3 m half extent. Every scenario has
// its own NavigationSystem and its own placement, so scenarios are independent of each other and of --benchmark_filter.
//
// Ticks go through World::update, which runs update() and then endTick(), where the tick's patches start on the workers;
// a later update() takes them up. The last benchmark argument is the gap between ticks in ms, standing in for the rest of
// a frame: 0 is back to back, 2 leaves the workers 2 ms before the next update. What a mesh costs by itself is in
// PatchableMesh.bench.cpp.
//
// Per scenario: World::update's time on the main thread per tick, and the ticks from the change until isBuilding() is
// false.
//
// BM_RealChunksGround loads the Quick Start planet (planets/quickstart.wsplanet, read only) and meshes its real ground out
// to 1 km round its landing, ground only (WORLDSIM_PLANET names another copy of the file, e.g. the main checkout's from a
// worktree); it is skipped when the file is absent.

#include "NavigationSystem.h"
#include <construction/ConstructionPoints.test.h>

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "../ColonyMembership.h"
#include "ShippedPriorityConfig.test.h"
#include "MovementSystem.h"
#include "PhysicsSystem.h"
#include "TimeSystem.h"
#include "WayLook.h"
#include "PlacedNothing.test.h"
#include "QuickStartLanding.bench.h"

#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/MemoryQueries.h"
#include "../components/Movement.h"
#include "../ShippedConfig.test.h"
#include "../components/Needs.h"
#include "../components/SourceReachMemo.h"
#include "../components/Task.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetBootstrap.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/AsyncChunkProcessor.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>
#include <nav/globe/NavFeed.h>

#include <cedar/utils/Log.h>

#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/GroundKeeper.h>
#include <world/globe/MadeUpGround.h>
#include <world/planet/PlanetGround.h>

#include <benchmark/benchmark.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace {

	using Clock = std::chrono::steady_clock;

	constexpr float	 kTickSeconds  = 1.0F / 60.0F;

	// The obstacle field's layout, by WORLDSIM_BENCH_FOREST (see the file comment).
	struct ObstacleLayout {
		double spacingM;
		bool   ageClasses; // the oak's three classes, else one 0.3 m rect
	};
	ObstacleLayout obstacleLayout() {
		const char* which = std::getenv("WORLDSIM_BENCH_FOREST");
		if (which != nullptr && std::strcmp(which, "sparse") == 0) {
			return {.spacingM = 5.22, .ageClasses = false}; // 128 m square / 600 obstacles
		}
		return {.spacingM = 3.54, .ageClasses = true}; // 1,000 m2 / 80 obstacles
	}
	constexpr float	 kFieldMeters = 1536.0F;
	constexpr float	 kAgentRadius  = 0.3F;
	constexpr double kRiverMiddleX = 768.0;
	constexpr double kRiverMiddleY = 600.0;
	const glm::vec2	 kColony{500.0F, 555.0F};
	const char*		kObstacleDef = "Bench_NavObstacle";

	// The middle of makeRiver's creek.
	float riverY(double x) {
		const double along = x - kRiverMiddleX;
		return static_cast<float>(kRiverMiddleY + 30.0 * std::sin(along / 45.0) + 6.0 * std::sin(along / 13.0));
	}

	std::uint32_t hashU32(std::uint32_t x) {
		x ^= x >> 16U;
		x *= 0x7feb352dU;
		x ^= x >> 15U;
		x *= 0x846ca68bU;
		x ^= x >> 16U;
		return x;
	}

	double atPercentile(std::vector<double> values, double p) {
		if (values.empty()) {
			return 0.0;
		}
		std::sort(values.begin(), values.end());
		return values[std::min(values.size() - 1, static_cast<std::size_t>(p * static_cast<double>(values.size())))];
	}

	double meanOf(const std::vector<double>& values) {
		double sum = 0.0;
		for (const double v : values) {
			sum += v;
		}
		return values.empty() ? 0.0 : sum / static_cast<double>(values.size());
	}

	struct Obstacle {
		world::ChunkCoordinate coord;
		glm::vec2			   position;
		std::uint8_t		   ageClass = 0;
	};

	// The world every scenario shares: the ground, where the obstacles stand, and the registries.
	struct ObstacleField {
		world::globe::test_support::MadeUpGround ground{world::WorldGrid::active().planet()};
		std::vector<Obstacle>					 obstacles;

		ObstacleField() {
			cedar::Logger::initialize();
			assets::ConstructionRegistry::Get().clear();
			assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string());

			const ObstacleLayout		layout = obstacleLayout();
			assets::AssetDefinition obstacle;
			obstacle.defName = kObstacleDef;
			if (layout.ageClasses) {
				obstacle.ageClasses = {{.name = "sapling", .weight = 0.15F}, {.name = "mature", .weight = 0.6F}, {.name = "veteran", .weight = 0.25F}};
				const float halfExtents[] = {0.125F, 0.225F, 0.36F};
				for (std::uint8_t a = 0; a < 3; ++a) {
					obstacle.setCollision(a, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {halfExtents[a], halfExtents[a]}});
				}
			} else {
				obstacle.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
			}
			assets::AssetRegistry::Get().registerTestDefinition(obstacle);

			ground.addCreek({
				.planet = ground.planet(),
				.middle = fromLanding(kRiverMiddleX, kRiverMiddleY).place(),
				.lengthMeters = 2800.0,
				.widthMeters = 8.0,
				.heading = 0.0,
			});
			ground.stand(fromLanding(kRiverMiddleX, kRiverMiddleX).place(), 1300.0);
			ecs::placeEveryChunk(ground.keeper());

			const int cells = static_cast<int>(kFieldMeters / layout.spacingM);
			for (int j = 0; j < cells; ++j) {
				for (int i = 0; i < cells; ++i) {
					const std::uint32_t h  = hashU32(static_cast<std::uint32_t>(j * 4096 + i));
					const float			jx = (static_cast<float>(h & 0xFFFFU) / 65535.0F - 0.5F) * 3.0F;
					const float			jy = (static_cast<float>(h >> 16U) / 65535.0F - 0.5F) * 3.0F;
					const glm::vec2		p{(static_cast<float>(i) + 0.5F) * static_cast<float>(layout.spacingM) + jx,
										  (static_cast<float>(j) + 0.5F) * static_cast<float>(layout.spacingM) + jy};
					if (std::abs(p.y - riverY(p.x)) >= 8.0F) {
						const float	  pick	   = static_cast<float>(hashU32(h) & 0xFFFFU) / 65535.0F;
						const uint8_t ageClass = !layout.ageClasses ? 0 : pick < 0.15F ? 0 : pick < 0.75F ? 1 : 2;
						obstacles.push_back({(kLanding + glm::vec2(p.x, p.y)).chunk(), p, ageClass});
					}
				}
			}
		}

		// A placement holding every obstacle.
		std::unique_ptr<assets::PlacementExecutor> place() const {
			auto placement = std::make_unique<assets::PlacementExecutor>(assets::AssetRegistry::Get());
			std::unordered_map<world::ChunkCoordinate, assets::AsyncChunkPlacementResult> byChunk;
			for (const Obstacle& t : obstacles) {
				assets::AsyncChunkPlacementResult& r = byChunk.try_emplace(t.coord, assets::AsyncChunkPlacementResult{.coord = t.coord}).first->second;
				assets::PlacedEntity e;
				e.defName			= kObstacleDef;
				e.offset			= assets::ChunkOffset::of(kLanding + t.position);
				e.traits.ageClass	= t.ageClass;
				r.spatialIndex.insert(e);
			}
			for (auto& [coord, result] : byChunk) {
				placement->storeChunkResult(std::move(result));
			}
			return placement;
		}

		const Obstacle& nearest(glm::vec2 p) const {
			return *std::min_element(obstacles.begin(), obstacles.end(), [p](const Obstacle& a, const Obstacle& b) {
				const glm::vec2 da = a.position - p;
				const glm::vec2 db = b.position - p;
				return da.x * da.x + da.y * da.y < db.x * db.x + db.y * db.y;
			});
		}
	};

	ObstacleField& obstacleField() {
		static ObstacleField field;
		return field;
	}

	struct TickStats {
		std::vector<double> mainUs;
		int					settledAt = -1;

		void report(benchmark::State& state) const {
			state.counters["ticks"]		 = static_cast<double>(mainUs.size());
			state.counters["mainMeanUs"] = meanOf(mainUs);
			state.counters["mainP99Us"]	 = atPercentile(mainUs, 0.99);
			state.counters["mainMaxUs"]	 = atPercentile(mainUs, 1.0);
			state.counters["settleAt"]	 = static_cast<double>(settledAt);
		}
	};

	// One NavigationSystem over the shared ground, with a placement of its own.
	struct Rig {
		std::unique_ptr<assets::PlacementExecutor> placement;
		construction::ConstructionWorld			   construction;
		ecs::World								   world;
		ecs::NavigationSystem&					   nav;
		std::vector<ecs::EntityID>				   movers;
		std::chrono::microseconds				   gap;

		explicit Rig(std::int64_t gapMs, world::globe::GroundKeeper* ground = &obstacleField().ground.keeper())
			: placement(obstacleField().place()),
			  nav(world.registerSystem<ecs::NavigationSystem>()),
			  gap(std::chrono::microseconds(gapMs * 1000)) {
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			nav.setGround(ground);
			nav.setPlacementData(placement.get());
			nav.setConstructionWorld(&construction);
		}

		// Swaps the obstacle field's placement for one holding nothing, for a scenario that measures ground alone.
		void placeNothing() {
			placement = std::make_unique<assets::PlacementExecutor>(assets::AssetRegistry::Get());
			nav.setPlacementData(placement.get());
		}

		// A mover meshes the disc of its sight distance plus the buffer around it.
		void addMover(world::WorldPoint at, float sightMeters = ecs::kDefaultSightRadius) {
			const ecs::EntityID e = world.createEntity();
			ecs::setPosition(world, e, at);
			world.addComponent<ecs::Colonist>(e, ecs::Colonist{"Bench"});
			world.addComponent<ecs::Task>(e, ecs::Task{});
			world.addComponent<ecs::AgentRadius>(e, ecs::AgentRadius{kAgentRadius, 1.0F});
			ecs::Memory memory;
			memory.sightRadius = sightMeters;
			world.addComponent<ecs::Memory>(e, std::move(memory));
			movers.push_back(e);
		}

		void moveMover(std::size_t i, glm::vec2 by) { ecs::setPosition(world, movers[i], world.getComponent<ecs::Location>(movers[i])->point + by); }

		// One World::update (update, then endTick), timed, then the gap.
		void tick(TickStats& stats) {
			if (!stats.mainUs.empty() && stats.settledAt < 0 && !nav.isBuilding()) {
				stats.settledAt = static_cast<int>(stats.mainUs.size());
			}
			const Clock::time_point start = Clock::now();
			world.update(kTickSeconds);
			stats.mainUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
			const Clock::time_point until = Clock::now() + gap;
			while (Clock::now() < until) {
				std::this_thread::yield();
			}
		}

		void ticks(TickStats& stats, int count) {
			for (int i = 0; i < count; ++i) {
				tick(stats);
			}
		}

		void ticksUntilSettled(TickStats& stats, int limit) {
			for (int i = 0; i < limit && stats.settledAt < 0; ++i) {
				tick(stats);
			}
		}

		void settle() { nav.finishPendingBuilds(); }

		// The route by ticket, ticking the world (no gap) until it is answered; `ticks` counts them.
		std::optional<ecs::NavigationSystem::RouteAnswer> route(glm::vec2 a, glm::vec2 b, const geometry::nav::BeliefFilter& belief, int& ticks) {
			const nav::RouteTicket ticket = nav.requestRoute(kLanding + a, std::array{kLanding + b}, kAgentRadius, belief);
			for (ticks = 0; ticks < 6000; ++ticks) {
				if (std::optional<ecs::NavigationSystem::RouteAnswer> answer = nav.takeRouteAnswer(ticket)) {
					return answer;
				}
				world.update(kTickSeconds);
			}
			nav.cancelRoute(ticket);
			return std::nullopt;
		}

		void wall(glm::vec2 a, glm::vec2 b, bool door) {
			const auto commit = construction.commitSegment(
				construction::test::landingFrame(), {std::llround(a.x * 1000.0F), std::llround(a.y * 1000.0F)},
				{std::llround(b.x * 1000.0F), std::llround(b.y * 1000.0F)},
				"Wood",
				"Standard",
				construction::kInvalidFoundation,
				construction.version()
			);
			for (const auto id : commit.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}
			if (door) {
				const auto op = construction.addOpening(commit.createdSegments.front(), 0.5F, "Door", "Wood", "Regular");
				construction.setOpeningState(op, construction::FoundationState::Built);
			}
		}
	};

	// The sight of a mover whose ground is meshed so far round him.
	float sightMeshing(float meters) {
		return meters - static_cast<float>(nav::globe::NavFeed::kSightBufferMeters);
	}

	void colony(Rig& rig, glm::vec2 at = kColony) {
		const glm::vec2 offsets[] = {{0.0F, 0.0F}, {6.0F, 3.0F}, {-5.0F, 4.0F}, {3.0F, -6.0F}, {-8.0F, -3.0F}};
		for (const glm::vec2 o : offsets) {
			rig.addMover(kLanding + (at + o));
		}
	}

	// The colony's mesh limits, ground and placed obstacles, from nothing.
	void BM_ColdSettle(benchmark::State& state) {
		for (auto _ : state) {
			Rig rig(state.range(0));
			colony(rig);
			TickStats stats;
			rig.ticksUntilSettled(stats, 6000);
			stats.report(state);
		}
	}

	void BM_Steady(benchmark::State& state) {
		for (auto _ : state) {
			Rig rig(state.range(0));
			colony(rig);
			rig.settle();
			TickStats stats;
			rig.ticks(stats, 600);
			stats.report(state);
		}
	}

	void BM_FellObstacle(benchmark::State& state) {
		for (auto _ : state) {
			Rig rig(state.range(0));
			colony(rig);
			rig.settle();
			const Obstacle& obstacle =obstacleField().nearest(kColony + glm::vec2{5.0F, 5.0F});
			rig.placement->removeEntity(obstacle.coord, kLanding + obstacle.position, kObstacleDef);
			TickStats stats;
			rig.ticks(stats, 120);
			stats.report(state);
		}
	}

	void BM_BuildWall(benchmark::State& state) {
		const bool door = state.range(0) != 0;
		for (auto _ : state) {
			Rig rig(state.range(1));
			colony(rig);
			rig.settle();
			rig.wall(kColony + glm::vec2{12.0F, 8.0F}, kColony + glm::vec2{20.0F, 8.0F}, door);
			TickStats stats;
			rig.ticks(stats, 120);
			stats.report(state);
		}
	}

	// range(0) movers on a grid 100 m apart over the obstacle field, the ground round each settled, then every one walking
	// 60 m east at 2 m/s and range(1) times game speed (a tick moves him that many times as far), into dense ground nobody
	// has meshed. Each tick runs as a frame does: update(), every mover's stride through stepWithinSight as MovementSystem
	// takes it, endTick(); the time is update()'s and endTick()'s. Strides that stepWithinSight cut short are counted.
	// range(2): gap.
	void BM_WalkingMovers(benchmark::State& state) {
		constexpr float kWalkSpeed	= 2.0F;
		constexpr float kWalkMeters = 60.0F;
		const auto		count		= static_cast<int>(state.range(0));
		const auto		speed		= static_cast<float>(state.range(1));
		const float		stride		= kWalkSpeed * kTickSeconds * speed;
		const int		tickCount	= static_cast<int>(std::ceil(kWalkMeters / stride));
		for (auto _ : state) {
			Rig		  rig(state.range(2));
			const int side = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
			for (int i = 0; i < count; ++i) {
				rig.addMover(kLanding + glm::vec2{60.0F + static_cast<float>(i % side) * 100.0F, 60.0F + static_cast<float>(i / side) * 100.0F});
			}
			rig.settle();
			TickStats			stats;
			std::uint64_t		strides = 0;
			std::uint64_t		stopped = 0;
			for (int t = 0; t < tickCount; ++t) {
				const Clock::time_point updateStart = Clock::now();
				rig.nav.update(kTickSeconds * speed);
				const double updateUs = std::chrono::duration<double, std::micro>(Clock::now() - updateStart).count();
				for (const ecs::EntityID mover : rig.movers) {
					const world::WorldPoint at = rig.world.getComponent<ecs::Location>(mover)->point;
					const world::WorldPoint to = at + glm::vec2{stride, 0.0F};
					const world::WorldPoint reached = rig.nav.stepWithinSight(mover, at, to);
					++strides;
					stopped += reached != to ? 1U : 0U;
					ecs::setPosition(rig.world, mover, reached);
				}
				const Clock::time_point endStart = Clock::now();
				rig.nav.endTick();
				stats.mainUs.push_back(updateUs + std::chrono::duration<double, std::micro>(Clock::now() - endStart).count());
				const Clock::time_point until = Clock::now() + rig.gap;
				while (Clock::now() < until) {
					std::this_thread::yield();
				}
			}
			stats.report(state);
			state.counters["movers"]	   = static_cast<double>(count);
			state.counters["speed"]		   = static_cast<double>(speed);
			state.counters["stopped"]	   = static_cast<double>(stopped);
			state.counters["stoppedShare"] = static_cast<double>(stopped) / static_cast<double>(strides);
		}
	}

	// The landing at load: all within kLandingSightMeters of the colony meshed with its water and placed obstacles in one
	// patch, once, which the call waits for.
	void BM_Landing(benchmark::State& state) {
		for (auto _ : state) {
			Rig										rig(0);
			const Clock::time_point					start = Clock::now();
			const ecs::NavigationSystem::GroupSpawn spawn = rig.nav.groupSpawnPoints(kLanding + kColony, 1, 0.0F, 0.0F, kAgentRadius);
			state.counters["callMs"] = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
			benchmark::DoNotOptimize(spawn.center);
		}
	}

	// Every mover walks 100 m east at 4 m/s.
	void BM_ColonistsWalk(benchmark::State& state) {
		for (auto _ : state) {
			Rig rig(state.range(0));
			colony(rig);
			rig.settle();
			TickStats stats;
			for (int i = 0; i < 1500; ++i) {
				for (std::size_t m = 0; m < rig.movers.size(); ++m) {
					rig.moveMover(m, {4.0F * kTickSeconds, 0.0F});
				}
				rig.tick(stats);
			}
			stats.report(state);
		}
	}

	void crowd(Rig& rig) {
		const glm::vec2 centres[] = {{380.0F, 380.0F}, {650.0F, 380.0F}, {380.0F, 700.0F}, {650.0F, 700.0F}};
		for (const glm::vec2 c : centres) {
			for (int k = 0; k < 5; ++k) {
				rig.addMover(kLanding + (c + glm::vec2{static_cast<float>(k) * 4.0F - 8.0F, static_cast<float>(k % 2) * 5.0F}));
			}
		}
	}

	// range(0): 0 settles from cold and then holds 600 ticks; 1 walks every mover 50 m east.
	void BM_Crowd20(benchmark::State& state) {
		const bool walk = state.range(0) != 0;
		for (auto _ : state) {
			Rig rig(state.range(1));
			crowd(rig);
			if (walk) {
				rig.settle();
			}
			TickStats stats;
			const int count = walk ? 750 : 600;
			for (int i = 0; i < count; ++i) {
				if (walk) {
					for (std::size_t m = 0; m < rig.movers.size(); ++m) {
						rig.moveMover(m, {4.0F * kTickSeconds, 0.0F});
					}
				}
				rig.tick(stats);
			}
			stats.report(state);
		}
	}

	// A colonist with nothing on his mind, under the player's direct control at `at`; none if he was refused it.
	std::optional<ecs::EntityID> addWalker(Rig& rig, ecs::AIDecisionSystem& ai, glm::vec2 at) {
		const ecs::EntityID e = rig.world.createEntity();
		ecs::setPosition(rig.world, e, kLanding + at);
		rig.world.addComponent<ecs::Velocity>(e, ecs::Velocity{{0.0F, 0.0F}});
		rig.world.addComponent<ecs::MovementTarget>(e, ecs::MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		ecs::NeedsComponent needs = ecs::testing::shippedNeeds();
		for (const std::string_view need : {"hunger", "thirst", "energy", "bladder", "digestion"}) {
			needs.get(need).value = 100.0F;
		}
		rig.world.addComponent<ecs::NeedsComponent>(e, needs);
		rig.world.addComponent<ecs::Memory>(e, ecs::Memory{});
		rig.world.addComponent<ecs::Inventory>(e, ecs::Inventory::createForColonist());
		rig.world.addComponent<ecs::Task>(e, ecs::Task{});
		rig.world.addComponent<ecs::DecisionTrace>(e, ecs::DecisionTrace{});
		rig.world.addComponent<ecs::SourceReachMemo>(e, ecs::SourceReachMemo{});
		rig.world.addComponent<ecs::Colonist>(e, ecs::Colonist{"Walker"});
		ecs::joinColony(rig.world, e);
		rig.world.addComponent<ecs::AgentRadius>(e, ecs::AgentRadius{kAgentRadius, 1.0F});
		if (ai.enterControl(e) != ecs::AIDecisionSystem::OrderRefusal::None) {
			return std::nullopt;
		}
		rig.movers.push_back(e);
		return e;
	}

	// 20 colonists, the real AI and movement, each walking a move order 80 m east with placed obstacles
	// streaming in ahead of them. Counts the path requests each tick: the replans. range(0): gap.
	void BM_ReplanWalk(benchmark::State& state) {
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}
		for (auto _ : state) {
			Rig					   rig(state.range(0));
			ecs::AIDecisionSystem& ai = rig.world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			ai.setNavigationSystem(&rig.nav);
			rig.world.registerSystem<ecs::MovementSystem>();
			rig.world.registerSystem<ecs::PhysicsSystem>();
			rig.settle();
			for (int i = 0; i < 20; ++i) {
				const glm::vec2		at = kColony + glm::vec2{static_cast<float>(i % 5) * 4.0F - 8.0F, static_cast<float>(i / 5) * 4.0F - 6.0F};
				const std::optional<ecs::EntityID> walker = addWalker(rig, ai, at);
				if (!walker.has_value()) {
					state.SkipWithError("a walker was refused direct control");
					return;
				}
				static_cast<void>(ai.issuePlayerMoveOrder(*walker, kLanding + (at + glm::vec2{80.0F, 0.0F})));
			}
			rig.settle();
			TickStats			stats;
			std::vector<double> perTick;
			const std::uint64_t first = rig.nav.routeStats().requests;
			std::uint64_t		last  = first;
			for (int i = 0; i < 600; ++i) {
				rig.tick(stats);
				const std::uint64_t requests = rig.nav.routeStats().requests;
				perTick.push_back(static_cast<double>(requests - last));
				last = requests;
			}
			last -= first;
			stats.report(state);
			state.counters["replans"]		 = static_cast<double>(last);
			state.counters["replansPerTick"] = meanOf(perTick);
			state.counters["replansMaxTick"] = atPercentile(perTick, 1.0);
		}
	}

	// From a move order to the first step it takes: range(0) colonists standing in the obstacle field at once, each
	// ordered 40 m off, on the real AI, nav and movement, ticking back to back. An iteration is one order each, and its
	// time the mean from the orders to the end of the tick each first moved in; ticks is how many that took.
	void BM_OrderToFirstStep(benchmark::State& state) {
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}
		constexpr int	kMostTicks = 600;
		constexpr float kOrderMeters = 40.0F; // inside the 46 m of ground meshed round each
		constexpr int	kHeadings = 8;
		const int		count = static_cast<int>(state.range(0));

		Rig					   rig(0);
		ecs::AIDecisionSystem& ai = rig.world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
		ai.setNavigationSystem(&rig.nav);
		rig.world.registerSystem<ecs::MovementSystem>();
		rig.world.registerSystem<ecs::PhysicsSystem>();
		rig.settle();
		std::vector<glm::vec2> starts;
		for (int i = 0; i < count; ++i) {
			starts.push_back(kColony + glm::vec2{static_cast<float>(i % 5) * 4.0F - 8.0F, static_cast<float>(i / 5) * 4.0F - 16.0F});
			if (!addWalker(rig, ai, starts.back()).has_value()) {
				state.SkipWithError("a walker was refused direct control");
				return;
			}
		}

		TickStats			unread;
		std::vector<double> stepTicks;
		int					heading = 0;
		for (auto _ : state) {
			// Everyone stands at his start again, with the ground round him meshed.
			for (std::size_t i = 0; i < rig.movers.size(); ++i) {
				rig.world.getComponent<ecs::Task>(rig.movers[i])->clear();
				rig.world.getComponent<ecs::MovementTarget>(rig.movers[i])->active = false;
				rig.world.getComponent<ecs::Velocity>(rig.movers[i])->value = {0.0F, 0.0F};
				ecs::setPosition(rig.world, rig.movers[i], kLanding + starts[i]);
			}
			rig.ticks(unread, 4);
			rig.settle();

			// A fan over the northern half: the river is 30 m south
			const double	angle = -3.14159265 * (static_cast<double>(heading++ % kHeadings) + 0.5) / kHeadings;
			const glm::vec2 order = kOrderMeters * glm::vec2(std::cos(angle), std::sin(angle));
			std::vector<bool>		stepped(rig.movers.size(), false);
			double					seconds = 0.0;
			std::size_t				waiting = rig.movers.size();
			const Clock::time_point asked = Clock::now();
			for (std::size_t i = 0; i < rig.movers.size(); ++i) {
				static_cast<void>(ai.issuePlayerMoveOrder(rig.movers[i], kLanding + (starts[i] + order)));
			}
			for (int tick = 1; tick <= kMostTicks && waiting > 0; ++tick) {
				rig.world.update(kTickSeconds);
				const double sinceAsked = std::chrono::duration<double>(Clock::now() - asked).count();
				for (std::size_t i = 0; i < rig.movers.size(); ++i) {
					if (!stepped[i] && world::distanceMeters(rig.world.getComponent<ecs::Location>(rig.movers[i])->point, kLanding + starts[i]) > 0.0) {
						stepped[i] = true;
						--waiting;
						seconds += sinceAsked;
						stepTicks.push_back(static_cast<double>(tick));
					}
				}
			}
			if (waiting > 0) {
				state.SkipWithError("a walker never took his first step");
				return;
			}
			state.SetIterationTime(seconds / static_cast<double>(count));
		}
		state.counters["ticks"] = meanOf(stepTicks);
	}

	// The route slice: range(0) requests kept pending round the colony (each answered one is
	// replaced by a new one between random points within 35 m of it), 600 ticks back to back. Reports
	// each slice's expansions, the main thread's time making the
	// requests (the belief copy and the label check), and the tick as the other scenarios do.
	void BM_RouteSlice(benchmark::State& state) {
		const auto pending = static_cast<std::size_t>(state.range(0));
		for (auto _ : state) {
			Rig rig(0);
			colony(rig);
			rig.settle();
			std::uint32_t seed = 9;
			const auto	  roundColony = [&seed] {
				   seed = hashU32(seed + 0x9e3779b9U);
				   return kColony + glm::vec2{(static_cast<float>(seed & 0xFFFFU) / 65535.0F - 0.5F) * 70.0F,
											  (static_cast<float>(seed >> 16U) / 65535.0F - 0.5F) * 70.0F};
			};
			std::vector<nav::RouteTicket> open;
			std::vector<double>			  requestUs;
			std::vector<double>			  sliceWork;
			TickStats stats;
			for (int t = 0; t < 600; ++t) {
				std::erase_if(open, [&](nav::RouteTicket ticket) { return rig.nav.takeRouteAnswer(ticket).has_value(); });
				const Clock::time_point start = Clock::now();
				while (open.size() < pending) {
					const glm::vec2 a = roundColony();
					open.push_back(rig.nav.requestRoute(kLanding + a, std::array{kLanding + roundColony()}, kAgentRadius));
				}
				requestUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
				const std::uint64_t slicesBefore = rig.nav.routeStats().slices;
				rig.tick(stats);
				if (rig.nav.routeStats().slices != slicesBefore) {
					sliceWork.push_back(static_cast<double>(rig.nav.routeStats().lastSliceWork));
				}
			}
			stats.report(state);
			const ecs::NavigationSystem::RouteStats& routes = rig.nav.routeStats();
			state.counters["pending"]		  = static_cast<double>(pending);
			state.counters["slices"]		  = static_cast<double>(routes.slices);
			state.counters["sliceWorkMean"]	  = meanOf(sliceWork);
			state.counters["sliceWorkMax"]	  = static_cast<double>(routes.maxSliceWork);
			state.counters["answered"]		  = static_cast<double>(routes.answered);
			state.counters["answeredAtOnce"] = static_cast<double>(routes.answeredAtOnce);
			state.counters["restarts"]		  = static_cast<double>(routes.restarts);
			state.counters["ticksHeld"]		  = static_cast<double>(routes.ticksHeld);
			state.counters["requestUsMean"]  = meanOf(requestUs);
			state.counters["requestUsMax"]	  = atPercentile(requestUs, 1.0);
			for (const nav::RouteTicket ticket : open) {
				rig.nav.cancelRoute(ticket);
			}
		}
	}

	// One need decision as AIDecisionSystem makes it, over the colony's meshed obstacles: a thirsty colonist at
	// the colony remembering range(0) water sources within 100 m, a third of them across the river (a
	// different component), deciding every tick. Times the AI system's update, which is that one decision
	// (the whole trace: the source filter, the option filter, the wander probe), and counts the route
	// requests it makes; nav runs between decisions so routes are answered.
	void BM_NeedDecisionRouted(benchmark::State& state) {
		const int sources = static_cast<int>(state.range(0));
		if (!ecs::loadShippedPriorityConfig()) {
			state.SkipWithError("priority-tuning.xml did not load");
			return;
		}
		for (auto _ : state) {
			// Thirst is met by the shipped drinking chain, which the decision offers and the actions start; both hold the
			// chains, so they go after the rig.
			ecs::testing::WiredChains chains = ecs::testing::WiredChains::of(
				ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
			);
			Rig					   rig(0);
			ecs::AIDecisionSystem& ai = rig.world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
			ai.setNavigationSystem(&rig.nav);
			rig.world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions());
			ecs::testing::wireChains(rig.world, ecs::testing::shippedEntries(), chains);
			colony(rig);
			const ecs::EntityID e = rig.world.createEntity();
			rig.world.addComponent<ecs::Appearance>(e, ecs::Appearance{"Human"});
			rig.world.addComponent<ecs::Action>(e, ecs::Action{});
			ecs::setPosition(rig.world, e, kLanding + kColony);
			rig.world.addComponent<ecs::Velocity>(e, ecs::Velocity{{0.0F, 0.0F}});
			rig.world.addComponent<ecs::MovementTarget>(e, ecs::MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
			ecs::NeedsComponent needs = ecs::testing::shippedNeeds();
			for (const std::string_view need : {"hunger", "energy", "bladder", "digestion"}) {
				needs.get(need).value = 100.0F;
			}
			needs.get("thirst").value = 30.0F;
			rig.world.addComponent<ecs::NeedsComponent>(e, needs);
			ecs::Memory	  memory;
			std::uint32_t seed = 23;
			const auto	  unit = [&seed] {
				   seed = hashU32(seed + 0x9e3779b9U);
				   return static_cast<float>(seed & 0xFFFFFFU) / static_cast<float>(0xFFFFFFU);
			};
			const auto drinkable = static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Drinkable));
			for (int i = 0; i < sources; ++i) {
				const float x = kColony.x + (unit() - 0.5F) * 200.0F;
				const float y = i % 3 == 2 ? riverY(x) + 10.0F + unit() * 50.0F : riverY(x) - 10.0F - unit() * 80.0F;
				memory.rememberWorldEntity(kLanding + glm::vec2{x, y}, 7, drinkable);
			}
			rig.world.addComponent<ecs::Memory>(e, std::move(memory));
			rig.world.addComponent<ecs::Inventory>(e, ecs::Inventory::createForColonist());
			rig.world.addComponent<ecs::Task>(e, ecs::Task{});
			rig.world.addComponent<ecs::DecisionTrace>(e, ecs::DecisionTrace{});
			rig.world.addComponent<ecs::SourceReachMemo>(e, ecs::SourceReachMemo{});
			rig.world.addComponent<ecs::Colonist>(e, ecs::Colonist{"Drinker"});
			ecs::joinColony(rig.world, e);
			rig.world.addComponent<ecs::AgentRadius>(e, ecs::AgentRadius{kAgentRadius, 1.0F});
			rig.settle();
			TickStats warmup;
			rig.ticks(warmup, 4);
			rig.settle();

			constexpr int		kDecisions = 200;
			std::vector<double> decisionUs;
			const std::uint64_t asked = rig.nav.routeStats().requests;
			for (int i = 0; i < kDecisions; ++i) {
				ecs::setPosition(rig.world, e, kLanding + kColony);
				ecs::requestDecision(*rig.world.getComponent<ecs::Task>(e));
				const Clock::time_point start = Clock::now();
				rig.world.updateOnly(ai, kTickSeconds);
				decisionUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
				rig.nav.update(kTickSeconds);
				rig.nav.endTick();
			}
			state.counters["sources"]			= sources;
			state.counters["decisionMeanUs"]	= meanOf(decisionUs);
			state.counters["decisionP99Us"]		= atPercentile(decisionUs, 0.99);
			state.counters["decisionMaxUs"]		= atPercentile(decisionUs, 1.0);
			state.counters["routeRequests"]		= static_cast<double>(rig.nav.routeStats().requests - asked);
		}
	}

	// The build tools' ground checks among obstacles: isAreaBuildableNow over a 4 m square footprint,
	// which the placement tool runs on its cursor every frame, and isLineBuildableOnceCleared over a 20 m wall
	// line, which the wall tool runs when a chain is committed, each read from every mesh triangle it
	// meets, at 200 spots round the colony. Reports the pair's mean and worst time at a spot.
	void BM_CursorCheck(benchmark::State& state) {
		for (auto _ : state) {
			Rig rig(0);
			colony(rig);
			rig.settle();
			std::uint32_t seed = 31;
			auto		  unit = [&seed] {
				 seed = hashU32(seed + 0x9e3779b9U);
				 return static_cast<float>(seed & 0xFFFFFFU) / static_cast<float>(0xFFFFFFU);
			};
			constexpr int kFrames = 200;
			double		  totalUs = 0.0;
			double		  maxUs	  = 0.0;
			int			  clear	  = 0;
			for (int i = 0; i < kFrames; ++i) {
				const glm::vec2				 at = kColony + glm::vec2{(unit() - 0.5F) * 60.0F, (unit() - 0.5F) * 30.0F};
				const std::vector<world::WorldPoint> footprint =
					ecs::test::pointsFromLanding({at, at + glm::vec2{4.0F, 0.0F}, at + glm::vec2{4.0F, 4.0F}, at + glm::vec2{0.0F, 4.0F}});
				const std::vector<world::WorldPoint> wall = ecs::test::pointsFromLanding({at, at + glm::vec2{20.0F, 0.0F}});
				const Clock::time_point				 start = Clock::now();
				clear += rig.nav.isAreaBuildableNow(footprint) ? 1 : 0;
				clear += rig.nav.isLineBuildableOnceCleared(wall) ? 1 : 0;
				const double us = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
				totalUs += us;
				maxUs = std::max(maxUs, us);
			}
			state.counters["frameMeanUs"] = totalUs / kFrames;
			state.counters["frameMaxUs"]  = maxUs;
			state.counters["clear"]		  = clear;
		}
	}

	// Where a move order goes, worked out on the main thread at the click, for a colonist with 100 m of ground meshed round
	// him, in the obstacle field. range(0) is the click: 0 on open ground 40 m off, 1 in the middle of a locked room 4 m by
	// 6 m, 2 in the middle of a locked yard 50 m square, from outside it. Reports the median and the worst time of a click,
	// and how far from it he is sent.
	void BM_MoveOrderPoint(benchmark::State& state) {
		constexpr int			   kClicks = 200;
		constexpr std::array	   kClicked{glm::vec2{40.0F, 0.0F}, glm::vec2{-40.0F, 0.0F}, glm::vec2{0.0F, -45.0F}};
		constexpr std::array	   kEnclosed{glm::vec2{0.0F}, glm::vec2{4.0F, 6.0F}, glm::vec2{50.0F, 50.0F}};
		const auto				   which = static_cast<std::size_t>(state.range(0));
		for (auto _ : state) {
			Rig rig(0);
			rig.addMover(kLanding + kColony, sightMeshing(100.0F));
			if (which != 0) {
				const glm::vec2 low = kColony + kClicked[which] - kEnclosed[which] * 0.5F;
				const glm::vec2 high = low + kEnclosed[which];
				rig.wall(low, {high.x, low.y}, true);
				rig.wall({high.x, low.y}, high, false);
				rig.wall(high, {low.x, high.y}, false);
				rig.wall({low.x, high.y}, low, false);
				if (rig.construction.segments().size() != 4 || rig.construction.openings().size() != 1 ||
					!rig.construction.setDoorSetting(rig.construction.openings().front().id, construction::DoorSetting::LockedClosed)) {
					state.SkipWithError("the enclosure or its lock was refused");
					return;
				}
			}
			rig.settle();
			rig.world.update(kTickSeconds); // takes in the lock
			rig.settle();

			const std::optional<world::WorldPoint> from = rig.nav.nearestPathablePoint(kLanding + kColony, kAgentRadius);
			const std::optional<world::WorldPoint> clicked = rig.nav.nearestPathablePoint(kLanding + (kColony + kClicked[which]), kAgentRadius);
			if (!from.has_value() || !clicked.has_value()) {
				state.SkipWithError("no ground to stand on or to click");
				return;
			}
			std::vector<double>					   clickUs;
			std::optional<world::WorldPoint> goal;
			for (int click = 0; click < kClicks; ++click) {
				const Clock::time_point start = Clock::now();
				goal = rig.nav.moveOrderPoint(*clicked, *from, kAgentRadius, {}, rig.movers.front());
				clickUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
			}
			if (!goal.has_value() || (*goal == *clicked) != (which == 0)) {
				state.SkipWithError("he is sent to the click exactly when it is on open ground, and here he wasn't");
				return;
			}
			state.counters["medianUs"] = atPercentile(clickUs, 0.5);
			state.counters["maxUs"]	   = atPercentile(clickUs, 1.0);
			state.counters["offMeters"] = world::distanceMeters(*clicked, *goal);
		}
	}

	// Which ends of a hectare's strips a colonist beside it has no way to, in the obstacle field, as one refused route to a
	// strip asks it on the main thread: medianUs and maxUs for all of it at once, then how many updates it takes at the steps the
	// colony has for it in each, and the dearest of them. range(0): 0 with walls all round the hectare, 1 with half the far one
	// left out, so it can be reached after all, 2 as 0 with 180 walls more, along the ends of the strips, so 720 of them lie in a
	// wall. range(1): how many of the 1,100 are asked at once.
	void BM_FieldEndsWithNoWay(benchmark::State& state) {
		constexpr int	kAsks = 50;
		constexpr float kSide = 100.0F;
		const bool		isOpen = state.range(0) == 1;
		const bool		isBuiltUp = state.range(0) == 2;
		const auto		asked = static_cast<std::size_t>(state.range(1));
		for (auto _ : state) {
			Rig rig(0);
			rig.addMover(kLanding + kColony, sightMeshing(160.0F));
			const glm::vec2 field = kColony + glm::vec2{-0.5F * kSide, -kSide - 10.0F};
			const glm::vec2 low = field - glm::vec2{2.0F};
			const glm::vec2 high = field + glm::vec2{kSide + 2.0F};
			rig.wall(low, {isOpen ? kColony.x : high.x, low.y}, false);
			rig.wall({high.x, low.y}, high, false);
			rig.wall(high, {low.x, high.y}, false);
			rig.wall({low.x, high.y}, low, false);
			for (int line = 1; isBuiltUp && line < 10; ++line) {
				for (int along = 0; along < 20; ++along) {
					const glm::vec2 start = field + glm::vec2{static_cast<float>(line) * 10.0F, static_cast<float>(along) * 5.0F};
					rig.wall(start, start + glm::vec2{0.0F, 4.0F}, false);
				}
			}
			if (rig.construction.segments().size() != (isBuiltUp ? 184U : 4U)) {
				state.SkipWithError("a wall was refused");
				return;
			}
			rig.settle();
			// From the middle of the field on, so that the first few lie in walls too where there are any.
			std::vector<world::WorldPoint> ends;
			for (int row = 0; row < 100; ++row) {
				for (int end = 0; end < 11; ++end) {
					const glm::vec2 at{static_cast<float>((end + 5) % 11) * 10.0F, static_cast<float>((row + 50) % 100) + 0.5F};
					ends.push_back(kLanding + (field + at));
				}
			}
			if (asked > ends.size()) {
				state.SkipWithError("fewer ends than asked");
				return;
			}
			ends.resize(asked);
			const std::optional<world::WorldPoint> from = rig.nav.nearestPathablePoint(kLanding + kColony, kAgentRadius);
			if (!from.has_value()) {
				state.SkipWithError("no ground to stand on");
				return;
			}
			std::vector<double> askUs;
			std::size_t			noWay = 0;
			for (int ask = 0; ask < kAsks; ++ask) {
				const Clock::time_point start = Clock::now();
				ecs::WayLook			look(rig.nav, *from, kAgentRadius, rig.movers.front());
				look.lookFor(ends);
				std::size_t steps = std::numeric_limits<std::size_t>::max();
				(void)look.goOn({}, *from, steps);
				askUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
				noWay = look.noWayTo().size();
			}
			std::vector<double> updateUs;
			ecs::WayLook		look(rig.nav, *from, kAgentRadius, rig.movers.front());
			look.lookFor(ends);
			for (auto progress = ecs::WayLook::Progress::Looking; progress == ecs::WayLook::Progress::Looking;) {
				std::size_t				steps = ecs::AIDecisionSystem::kLookStepsAnUpdate;
				const Clock::time_point start = Clock::now();
				progress = look.goOn({}, *from, steps);
				updateUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
			}
			if (isOpen ? noWay > (ends.size() + 1) / 2 : noWay != ends.size()) {
				state.SkipWithError("he has a way to most of the ends exactly when a wall is left open, and here he hadn't");
				return;
			}
			state.counters["medianUs"] = atPercentile(askUs, 0.5);
			state.counters["maxUs"]	   = atPercentile(askUs, 1.0);
			state.counters["noWay"]	   = static_cast<double>(noWay);
			state.counters["updates"] = static_cast<double>(updateUs.size());
			state.counters["dearestUpdateUs"] = atPercentile(updateUs, 1.0);
		}
	}

	// Whether a colonist 305 m from where he stood is still on the same ground, in the obstacle field, told at once.
	void BM_StillOnHisGroundFarOff(benchmark::State& state) {
		constexpr int kAsks = 50;
		for (auto _ : state) {
			Rig rig(0);
			rig.addMover(kLanding + kColony, sightMeshing(340.0F));
			rig.settle();
			const std::optional<world::WorldPoint> stood = rig.nav.nearestPathablePoint(kLanding + kColony, kAgentRadius);
			const std::optional<world::WorldPoint> stands =
				rig.nav.nearestPathablePoint(kLanding + (kColony + glm::vec2{-200.0F, -230.0F}), kAgentRadius);
			if (!stood.has_value() || !stands.has_value()) {
				state.SkipWithError("no ground to stand on");
				return;
			}
			std::vector<double> askUs;
			for (int ask = 0; ask < kAsks; ++ask) {
				const Clock::time_point start = Clock::now();
				ecs::WayLook				 look(rig.nav, *stood, kAgentRadius, rig.movers.front());
				std::size_t				steps = std::numeric_limits<std::size_t>::max();
				const ecs::WayLook::Progress progress = look.goOn({}, *stands, steps);
				askUs.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
				if (progress != ecs::WayLook::Progress::Done) {
					state.SkipWithError("he has no way there");
					return;
				}
			}
			state.counters["medianUs"] = atPercentile(askUs, 0.5);
			state.counters["maxUs"]	   = atPercentile(askUs, 1.0);
		}
	}

	// Two colonists 160 m apart on connected ground.
	void BM_TwoGroupsApart(benchmark::State& state) {
		for (auto _ : state) {
			Rig				rig(state.range(0));
			const glm::vec2 a{300.0F, 470.0F};
			const glm::vec2 b{460.0F, 470.0F};
			rig.addMover(kLanding + a);
			rig.addMover(kLanding + b);
			rig.settle();
			int		   pathTicks		 = 0;
			const auto answer			 = rig.route(a + glm::vec2{1.0F, 0.0F}, b + glm::vec2{1.0F, 0.0F}, {}, pathTicks);
			state.counters["pathTicks"] = pathTicks;
			state.counters["routes"]	 = answer.has_value() && answer->outcome == nav::RouteOutcome::Routed ? 1.0 : 0.0;
		}
	}

	// A wall built once a wide round of ground is meshed, open but for its water: one mover at the field's middle, whose
	// sight meshes range(0) metres round him.
	void BM_WallEditMeshedChunks(benchmark::State& state) {
		const auto								 meters = static_cast<float>(state.range(0));
		world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
		const world::WorldPoint					 middle = kLanding + kColony;
		ground.stand(middle.place(), meters + 400.0);
		ecs::placeEveryChunk(ground.keeper());
		for (auto _ : state) {
			Rig rig(state.range(1), &ground.keeper());
			rig.placeNothing();
			rig.addMover(middle, sightMeshing(meters));
			rig.settle();
			rig.wall(kColony + glm::vec2{12.0F, 8.0F}, kColony + glm::vec2{20.0F, 8.0F}, false);
			TickStats stats;
			rig.ticks(stats, 10);
			stats.report(state);
		}
	}

	// The real ground out to 1 km round the Quick Start landing, without its plants, ticked until settled.
	void BM_RealChunksGround(benchmark::State& state) {
		constexpr float					kMeters = 1000.0F;
		const bench::QuickStartLanding* landing = bench::quickStartLanding(state);
		if (landing == nullptr) {
			return;
		}
		const world::PlanetGround  planet(landing->planet, std::make_shared<const world::globe::GroundChunks>(world::WorldGrid::active().planet()));
		world::globe::GroundKeeper ground({
			.chunks = planet.chunks(),
			.make = [&planet](world::globe::ChunkName name) { return planet.make(name); },
			.field = world::defaultSurfaceFieldParams(),
			.workers = 2,
		});
		static_cast<void>(ground.hold({
			.kind = world::HoldKind::Mover, .outline = {landing->drop.place()}, .takeMeters = kMeters + 400.0, .keepMeters = kMeters + 400.0
		}));
		ground.finish();
		ecs::placeEveryChunk(ground);
		for (auto _ : state) {
			Rig rig(state.range(0), &ground);
			rig.placeNothing();
			rig.addMover(landing->drop, sightMeshing(kMeters));
			TickStats stats;
			rig.ticksUntilSettled(stats, 6000);
			stats.report(state);
		}
	}

} // namespace

// The last argument of every row is the gap between ticks in ms.
BENCHMARK(BM_ColdSettle)->Arg(0)->Arg(2)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Steady)->Arg(0)->Arg(2)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_FellObstacle)->Arg(0)->Arg(2)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_BuildWall)->Args({0, 0})->Args({0, 2})->Args({1, 0})->Args({1, 2})->Iterations(1)->Unit(benchmark::kMillisecond);
// BM_WalkingMovers: movers, game speed, gap.
BENCHMARK(BM_WalkingMovers)
	->ArgsProduct({{1, 10, 50, 100}, {1, 10}, {0, 2}})
	->Iterations(1)
	->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Landing)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ColonistsWalk)->Arg(0)->Arg(2)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Crowd20)->Args({0, 0})->Args({0, 2})->Args({1, 0})->Args({1, 2})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_ReplanWalk)->Arg(0)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_OrderToFirstStep)->Arg(1)->Arg(20)->Iterations(512)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_RouteSlice)->Arg(1)->Arg(20)->Arg(200)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_NeedDecisionRouted)->Arg(1)->Arg(5)->Arg(40)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_CursorCheck)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_MoveOrderPoint)->Arg(0)->Arg(1)->Arg(2)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_FieldEndsWithNoWay)->ArgsProduct({{0, 1, 2}, {1, 12, 1100}})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_StillOnHisGroundFarOff)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_TwoGroupsApart)->Arg(0)->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_WallEditMeshedChunks)->Args({500, 0})->Args({1500, 0})->Iterations(1)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_RealChunksGround)->Arg(0)->Arg(2)->Iterations(1)->Unit(benchmark::kMillisecond);
