// The main thread's time a tick for what colonists see and what the player has seen, VisionSystem's and
// PlayerVisibilitySystem's together, where sight costs most, and what the seen record holds after hours of walking.
//
// Colonists walk at 2 m/s, `paces` times that where a run would take too long, on headings that change every few seconds,
// turned back at the edge. Vision looks as often as in the game.

#include "DoorSystem.h"
#include "PlayerVisibilitySystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

#include "../ColonyMembership.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Colonist.h"
#include "../components/Location.h"
#include "../components/Memory.h"

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>

#include <benchmark/benchmark.h>
#include <test-support/RepoRoot.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <malloc.h>
#include <ticks/Tick.h>
#endif

using ecs::test::kLanding;

namespace {

	using namespace ecs;
	using Clock = std::chrono::steady_clock;

	constexpr const char* kTreeDefName = "Bench_Tree";

	double millisecondsSince(Clock::time_point start) {
		return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
	}

	// Bytes in use on the program's heap, its blocks' own overhead left out.
	double heapMegabytes() {
		std::size_t bytes = 0;
#ifdef _WIN32
		_HEAPINFO entry{};
		while (_heapwalk(&entry) == _HEAPOK) {
			bytes += entry._useflag == _USEDENTRY ? entry._size : 0;
		}
#endif
		return static_cast<double>(bytes) / (1024.0 * 1024.0);
	}

	struct Crew {
		int	   colonists = 1;
		int	   ticks = 3'000;
		double paces = 1.0;
		double turnBackMeters = 60.0;
	};

	struct Colony {
		World							world;
		TimeSystem&						time = world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem&					vision = world.registerSystem<VisionSystem>();
		PlayerVisibilitySystem&			visibility = world.registerSystem<PlayerVisibilitySystem>();
		construction::ConstructionWorld walls;

		struct Walker {
			EntityID   colonist = 0;
			glm::dvec2 at{0.0, 0.0};
			double	   heading = 0.0;
		};
		std::vector<Walker> walkers;

		Colony() {
			assets::ConstructionRegistry::Get().clear();
			assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets/config/construction").string());
			assets::AssetDefinition tree;
			tree.defName = kTreeDefName;
			assets::AssetRegistry::Get().registerTestDefinition(tree);
			visibility.revealLanding(kLanding, 150.0F);
		}
		~Colony() {
			assets::AssetRegistry::Get().clearDefinitions();
			assets::ConstructionRegistry::Get().clear();
		}
		Colony(const Colony&) = delete;
		Colony& operator=(const Colony&) = delete;

		// Square trunks 0.28 to 0.6 m wide at random over a square, one in forty 1.4 m.
		void addTrees(double halfMeters, std::size_t count) {
			std::mt19937							   random(1'723);
			std::uniform_real_distribution<double>	   across(-halfMeters, halfMeters);
			std::vector<NavigationSystem::SolidChange> trees;
			for (std::size_t tree = 0; tree < count; ++tree) {
				const double	   x = across(random);
				const std::int64_t half = tree % 40 == 0 ? 700 : 140 + static_cast<std::int64_t>(random() % 160);
				trees.push_back(
					{.key = {(kLanding + glm::dvec2(x, across(random))).place(), static_cast<std::int64_t>(tree)},
					 .isIn = true,
					 .defName = kTreeDefName,
					 .outlines = {{{-half, -half}, {half, -half}, {half, half}, {-half, half}}}}
				);
			}
			vision.takeSolids(trees, -1'000'000'000);
		}

		// Thirty houses of two rooms, seven walls each, 14 m apart, a door in the front and one between the rooms. Each further
		// thirty stand 210 m on, out of sight of the ones before.
		void addTown(int blocks = 1) {
			vision.setConstructionWorld(&walls);
			visibility.setConstructionWorld(&walls);
			for (int row = 0; row < 5 * blocks; ++row) {
				for (int column = 0; column < 6; ++column) {
					const geometry::Vec2i64 low{(2 * column - 6) * 7'000 + 1'500 + (row / 5 * 210'000), (2 * (row % 5) - 5) * 7'000 + 1'500};
					const world::Frame			house = world::Frame::at(construction::test::at(low));
					const auto				wall = [&](geometry::Vec2i64 from, geometry::Vec2i64 to, bool hasDoor) {
						 const auto made = walls.commitSegment(
							 house,
							 from,
							 to,
							 "Wood",
							 "Standard",
							 construction::kInvalidFoundation,
							 walls.version()
						 );
						 for (const construction::SegmentId id : made.createdSegments) {
							 walls.setSegmentState(id, construction::FoundationState::Built);
						 }
						 if (hasDoor) {
							 walls.setOpeningState(
								 walls.addOpening(made.id, 0.5F, "Door", "Wood", "Regular"), construction::FoundationState::Built
							 );
						 }
					};
					wall({0, 0}, {5'000, 0}, true);
					wall({5'000, 0}, {5'000, 9'000}, false);
					wall({5'000, 9'000}, {0, 9'000}, false);
					wall({0, 9'000}, {0, 5'000}, false);
					wall({0, 5'000}, {0, 0}, false);
					wall({0, 5'000}, {5'000, 5'000}, true);
				}
			}
		}

		void addColonists(int count) {
			for (int index = 0; index < count; ++index) {
				const double angle = 2.0 * std::numbers::pi * index / count;
				addColonist(20.0 * glm::dvec2(std::cos(angle), std::sin(angle)), angle * 3.0);
			}
		}

		void addColonist(const glm::dvec2& at, double heading = 0.0) {
			const Walker& walker = walkers.emplace_back(Walker{.colonist = world.createEntity(), .at = at, .heading = heading});
			setPosition(world, walker.colonist, kLanding + walker.at);
			world.addComponent<Colonist>(walker.colonist, Colonist{"Walker"});
			joinColony(world, walker.colonist);
			world.addComponent<Memory>(walker.colonist, Memory{});
		}
	};

	void walk(benchmark::State& state, Colony& colony, const Crew& crew) {
		std::mt19937						   random(7);
		std::uniform_real_distribution<double> share(-1.0, 1.0);
		colony.addColonists(crew.colonists);
		for ([[maybe_unused]] auto iteration : state) {
			const double		heapBefore = heapMegabytes();
			std::vector<double> ticks;
			double				looking = 0.0;
			for (int tick = 0; tick < crew.ticks; ++tick) {
				for (Colony::Walker& walker : colony.walkers) {
					if (tick % 240 == 0) {
						walker.heading += share(random);
					}
					if (glm::length(walker.at) > crew.turnBackMeters) {
						walker.heading = std::atan2(-walker.at.y, -walker.at.x) + 0.5 * share(random);
					}
					walker.at += glm::dvec2(std::cos(walker.heading), std::sin(walker.heading)) * (2.0 * crew.paces * ticks::kSeconds);
					setPosition(colony.world, walker.colonist, kLanding + walker.at);
				}
				const Clock::time_point start = Clock::now();
				colony.vision.update(ticks::kSeconds);
				looking += millisecondsSince(start);
				colony.visibility.update(ticks::kSeconds);
				ticks.push_back(millisecondsSince(start));
			}
			double whole = 0.0;
			for (const double tick : ticks) {
				whole += tick;
			}
			std::ranges::sort(ticks);
			const auto& mesh = colony.visibility.seenArea().record().mesh();
			state.SetIterationTime(whole / 1'000.0);
			state.counters["msTick"] = whole / static_cast<double>(ticks.size());
			state.counters["looks"] = looking / static_cast<double>(ticks.size());
			state.counters["p99"] = ticks[ticks.size() * 99 / 100];
			state.counters["most"] = ticks.back();
			state.counters["pending"] = static_cast<double>(colony.visibility.seenArea().shapesPending());
			state.counters["rings"] = static_cast<double>(colony.visibility.seenArea().ringsRegistered());
			state.counters["vertices"] = static_cast<double>(mesh.vertices().size());
			state.counters["MB"] = heapMegabytes() - heapBefore;
			state.counters["km2"] = colony.visibility.seenArea().record().squareMeters() / 1.0e6;
		}
	}

	void BM_SightTickForest(benchmark::State& state) {
		Colony colony;
		colony.addTrees(130.0, 5'000);
		walk(state, colony, {.colonists = static_cast<int>(state.range(0)), .turnBackMeters = 90.0});
	}

	void BM_SightTickTown(benchmark::State& state) {
		Colony colony;
		colony.addTown();
		state.counters["walls"] = static_cast<double>(colony.walls.segments().size());
		walk(state, colony, {.colonists = static_cast<int>(state.range(0))});
	}

	// Vision's tick when a wall of the town has just been built or taken down, and one when none has, nobody walking.
	void BM_SightTickWallBuilt(benchmark::State& state) {
		Colony colony;
		colony.addTown();
		colony.addColonists(3);
		colony.vision.setUpdateInterval(1);
		const construction::SegmentId wall = colony.walls.segments().front().id;
		bool						  isBuilt = true;
		for ([[maybe_unused]] auto iteration : state) {
			if (state.range(0) != 0) {
				isBuilt = !isBuilt;
				colony.walls.setSegmentState(
					wall, isBuilt ? construction::FoundationState::Built : construction::FoundationState::Blueprint
				);
			}
			const Clock::time_point start = Clock::now();
			colony.vision.update(ticks::kSeconds);
			state.SetIterationTime(millisecondsSince(start) / 1'000.0);
		}
	}

	// The ticks of a pass in which a house's front door has just opened or shut, with some colonists in the street before it,
	// all of them in sight of it, and one in the back room who isn't. The time is the whole pass's; `worstMs` is its slowest
	// tick, on average, and `mostMs` the slowest of all.
	void BM_SightTickDoor(benchmark::State& state) {
		constexpr int kAbreast = 10;
		Colony		  colony;
		colony.addTown();
		DoorSystem& doors = colony.world.registerSystem<DoorSystem>();
		doors.setConstructionWorld(&colony.walls);
		// The sixteenth house's, at (4, -5.5) in a street 5 m wide.
		const construction::OpeningId door = colony.walls.openings()[30].id;
		colony.addColonist({4.0, 1.5});
		for (int index = 0; index < static_cast<int>(state.range(0)); ++index) {
			colony.addColonist({1.75 + (0.5 * (index % kAbreast)), -6.3 - (0.9 * (index / kAbreast))});
		}
		const auto pass = [&](bool isOpen) {
			colony.walls.setDoorSetting(door, isOpen ? construction::DoorSetting::AlwaysOpen : construction::DoorSetting::LockedClosed);
			double whole = 0.0;
			double worst = 0.0;
			for (std::uint32_t tick = 0; tick < vision::kSightPassUpdates; ++tick) {
				const Clock::time_point start = Clock::now();
				doors.update(ticks::kSeconds);
				colony.vision.update(ticks::kSeconds);
				const double tickMs = millisecondsSince(start);
				whole += tickMs;
				worst = std::max(worst, tickMs);
			}
			return std::pair(whole, worst);
		};
		bool isOpen = false;
		pass(isOpen);
		const std::uint64_t buildsBefore = colony.vision.polygonBuildCount();
		double				worstTicks = 0.0;
		double				most = 0.0;
		for ([[maybe_unused]] auto iteration : state) {
			isOpen = !isOpen;
			const auto [whole, worst] = pass(isOpen);
			state.SetIterationTime(whole / 1'000.0);
			worstTicks += worst;
			most = std::max(most, worst);
		}
		state.counters["looks"] =
			benchmark::Counter(static_cast<double>(colony.vision.polygonBuildCount() - buildsBefore), benchmark::Counter::kAvgIterations);
		state.counters["worstMs"] = benchmark::Counter(worstTicks, benchmark::Counter::kAvgIterations);
		state.counters["mostMs"] = most;
	}

	// The tick of doors, sight and the seen record with one colonist who goes in and out of one doorway, in a town of more and
	// more doors nobody is near: `quietUs` when no door opens or shuts, `changeUs` when that one does. Vision passes every tick,
	// so a change is taken up in its own.
	void BM_SightTickFarDoors(benchmark::State& state) {
		Colony colony;
		colony.addTown(static_cast<int>(state.range(0)));
		DoorSystem& doors = colony.world.registerSystem<DoorSystem>();
		doors.setConstructionWorld(&colony.walls);
		colony.addColonist({4.0, -5.5});
		const EntityID colonist = colony.walkers.front().colonist;
		colony.world.addComponent<AgentRadius>(colonist, AgentRadius{});
		colony.vision.setUpdateInterval(1);
		const auto tickAt = [&](const glm::dvec2& at) {
			setPosition(colony.world, colonist, kLanding + at);
			colony.time.update(ticks::kSeconds);
			const Clock::time_point start = Clock::now();
			doors.update(ticks::kSeconds);
			colony.vision.update(ticks::kSeconds);
			colony.visibility.update(ticks::kSeconds);
			return millisecondsSince(start);
		};
		const glm::dvec2 inTheDoorway{4.0, -5.5};
		const glm::dvec2 inTheStreet{4.0, -8.5};
		for (int tick = 0; tick < 400; ++tick) { // the town comes in
			tickAt(tick < 200 ? inTheDoorway : inTheStreet);
		}
		double quietMs = 0.0;
		double changeMs = 0.0;
		int	   quiet = 0;
		int	   changes = 0;
		for ([[maybe_unused]] auto iteration : state) {
			double whole = 0.0;
			for (int tick = 0; tick < 200; ++tick) {
				const std::uint64_t before = doors.stateVersion();
				const double		tickMs = tickAt(tick < 20 ? inTheDoorway : inTheStreet);
				whole += tickMs;
				(doors.stateVersion() == before ? quietMs : changeMs) += tickMs;
				++(doors.stateVersion() == before ? quiet : changes);
			}
			state.SetIterationTime(whole / 1'000.0);
		}
		state.counters["doors"] = static_cast<double>(colony.walls.openings().size());
		state.counters["changes"] = changes;
		state.counters["quietUs"] = 1'000.0 * quietMs / std::max(1, quiet);
		state.counters["changeUs"] = 1'000.0 * changeMs / std::max(1, changes);
	}

	// Hours of three colonists' walks at ten times their pace, over 2 km each way with a tree here and there.
	void BM_SeenRecordAfterHours(benchmark::State& state) {
		Colony colony;
		colony.addTrees(2'000.0, 40'000);
		walk(
			state,
			colony,
			{.colonists = 3, .ticks = static_cast<int>(state.range(0)) * 60 * 60 * static_cast<int>(ticks::kUpdatesPerSecond) / 10, .paces = 10.0, .turnBackMeters = 2'000.0}
		);
	}

} // namespace

BENCHMARK(BM_SightTickForest)->Arg(1)->Arg(12)->Arg(40)->Iterations(1)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_SightTickTown)->Arg(3)->Arg(30)->Iterations(1)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_SightTickWallBuilt)->Arg(0)->Arg(1)->UseManualTime()->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_SightTickDoor)->Arg(0)->Arg(1)->Arg(10)->Arg(50)->UseManualTime()->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_SightTickFarDoors)->Arg(1)->Arg(10)->Arg(40)->Iterations(20)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_SeenRecordAfterHours)->Arg(1)->Arg(3)->Iterations(1)->UseManualTime()->Unit(benchmark::kMillisecond);
