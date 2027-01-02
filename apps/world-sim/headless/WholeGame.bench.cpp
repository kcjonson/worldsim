// What a whole game costs a frame: every system at once, on the Quick Start landing, with colonists cutting, hauling, and
// building, deer beside them, and walled rooms to haul into. docs/technical/simulation-threading.md (Cost) says how these fill its table.
//
// Each run lands anew and plays kSettleSeconds before it counts, so the mesh round the landing is made and everybody has
// something to do. A frame runs every update due in it, however long they take. The counters are per frame, and per mover and frame where they say so; those are timed on frames of
// their own after the rest, since timing each mover costs something too.

#include "HeadlessGame.h"
#include "MadeUpWork.h"

#include <ecs/DecisionCounts.h>
#include <ecs/SightCounts.h>
#include <ecs/SystemCosts.h>
#include <ecs/TestPlanet.test.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	namespace {

		constexpr double	  kFrameSeconds = 1.0 / 60.0;
		constexpr std::size_t kSettleSteps = 20 * 60;
		constexpr std::size_t kCountedSteps = 30 * 60;
		constexpr std::size_t kMoverSteps = 10 * 60;
		constexpr double	  kBudgetMilliseconds = 12.0; // kMostUpdateMilliseconds in GameScene.cpp

		struct Shared {
			GameData										data;
			std::shared_ptr<const worldgen::GeneratedWorld> planet = readPlanet();
			std::optional<RecordedStart>					start = planet != nullptr ? quickStartOn(planet) : std::nullopt;
		};
		const Shared& shared() {
			static const Shared once;
			return once;
		}

		void perMover(benchmark::State& state, const char* name, double milliseconds, std::size_t movers) {
			if (movers > 0) {
				state.counters[std::string("us/") + name] = 1000.0 * milliseconds / static_cast<double>(kMoverSteps * movers);
			}
		}

		void sightPasses(benchmark::State& state, const ecs::SightCounts& sight) {
			if (sight.passes == 0) {
				return;
			}
			const auto passes = static_cast<double>(sight.passes);
			state.counters["sight_us/whole"] = 1000.0 * sight.milliseconds / passes;
			for (std::size_t part = 0; part < ecs::kSightPartNames.size(); ++part) {
				state.counters[std::string("sight_us/") + ecs::kSightPartNames[part]] = 1000.0 * sight.partMilliseconds[part] / passes;
			}
			state.counters["sight_us/counting"] = 1000.0 * sight.countingMilliseconds / passes;
			state.counters["looks/all"] = static_cast<double>(sight.looks) / passes;
			state.counters["looks/stood_still"] = static_cast<double>(sight.stoodStill) / passes;
			state.counters["looks/unchanged"] = static_cast<double>(sight.unchanged) / passes;
		}

		void playWith(benchmark::State& state, std::size_t rooms) {
			const auto colonists = static_cast<std::size_t>(state.range(0));
			const auto deer = static_cast<std::size_t>(state.range(1));
			const auto speed = state.range(2) == 10 ? ecs::GameSpeed::VeryFast : state.range(2) == 3 ? ecs::GameSpeed::Fast : ecs::GameSpeed::Normal;
			if (!shared().data.errors().empty()) {
				state.SkipWithError(shared().data.errors().front());
				return;
			}
			if (!shared().start) {
				state.SkipWithMessage("no planet (WORLDSIM_PLANET)");
				return;
			}
			for (auto _ : state) {
				HeadlessGame game(
					{.data = shared().data,
					 .planet = shared().planet,
					 .game = {.start = *shared().start, .orders = {}}}
				);
				if (const std::string why = giveWork(game, {.colonists = colonists, .deer = deer, .rooms = rooms}); !why.empty()) {
					state.SkipWithError(why);
					return;
				}
				ecs::World& entities = game.entities();
				auto&		decisions = entities.getSystem<ecs::AIDecisionSystem>();
				entities.getSystem<ecs::TimeSystem>().setSpeed(speed);
				for (std::size_t step = 0; step < kSettleSteps; ++step) {
					game.frame(kFrameSeconds);
				}

				entities.resetSystemCosts();
				decisions.resetDecisionCounts();
				std::vector<double> frames;
				frames.reserve(kCountedSteps);
				int updates = 0;
				for (std::size_t step = 0; step < kCountedSteps; ++step) {
					const auto start = std::chrono::steady_clock::now();
					updates += game.frame(kFrameSeconds);
					frames.push_back(ecs::millisecondsSince(start));
				}
				double all = 0.0;
				for (const double frame : frames) {
					all += frame;
				}
				state.SetIterationTime(all / 1000.0);
				std::ranges::sort(frames);
				state.counters["frame_ms"] = all / static_cast<double>(kCountedSteps);
				state.counters["frame_p99_ms"] = frames[frames.size() * 99 / 100];
				state.counters["updates_a_second"] = updates / (static_cast<double>(kCountedSteps) * kFrameSeconds);
				// Here every update due is run. In the game such a frame would leave some out, and play would slow down.
				state.counters["frames_over_budget_%"] =
					100.0 * static_cast<double>(frames.end() - std::ranges::upper_bound(frames, kBudgetMilliseconds)) / static_cast<double>(frames.size());
				for (const ecs::SystemCost& cost : entities.systemCosts()) {
					state.counters[std::string("ms/") + cost.name] =
						(cost.updateMilliseconds + cost.endTickMilliseconds) / static_cast<double>(kCountedSteps);
				}
				for (const ecs::MoverKind kind : {ecs::MoverKind::Colonist, ecs::MoverKind::Animal}) {
					const std::string		 who = kind == ecs::MoverKind::Colonist ? "colonists" : "deer";
					const ecs::DecisionCount total = decisions.decisionCounts().total(kind);
					state.counters["decisions/" + who] = static_cast<double>(total.made) / static_cast<double>(kCountedSteps);
					state.counters["changed/" + who] = static_cast<double>(total.changed) / static_cast<double>(kCountedSteps);
					for (std::size_t cause = 0; cause < ecs::kDecisionCauses; ++cause) {
						if (const ecs::DecisionCount& count = decisions.decisionCounts().of(kind, static_cast<ecs::DecisionCause>(cause)); count.made > 0) {
							const std::string why = who + "/" + ecs::kDecisionCauseNames[cause];
							state.counters["decisions/" + why] = static_cast<double>(count.made) / static_cast<double>(kCountedSteps);
							state.counters["changed/" + why] = static_cast<double>(count.changed) / static_cast<double>(kCountedSteps);
						}
					}
				}

				const auto&			vision = entities.getSystem<ecs::VisionSystem>();
				const std::uint64_t shapesBefore = vision.buildCount();
				const std::uint64_t polygonsBefore = vision.polygonBuildCount();
				entities.timeMovers(true);
				entities.resetSystemCosts();
				decisions.resetDecisionCounts();
				for (std::size_t step = 0; step < kMoverSteps; ++step) {
					game.frame(kFrameSeconds);
				}
				double colonistMilliseconds = 0.0;
				double deerMilliseconds = 0.0;
				for (const ecs::SystemCost& cost : entities.systemCosts()) {
					colonistMilliseconds += cost.colonists.milliseconds;
					deerMilliseconds += cost.animals.milliseconds;
				}
				if (const ecs::DecisionCount timed = decisions.decisionCounts().total(ecs::MoverKind::Colonist); timed.made > 0) {
					state.counters["us/decision"] = 1000.0 * timed.milliseconds / static_cast<double>(timed.made);
				}
				perMover(state, "colonist", colonistMilliseconds, colonists);
				perMover(state, "deer", deerMilliseconds, deer);
				// Never reset: nothing was counted before the movers were timed.
				sightPasses(state, vision.sightCounts());
				if (const auto passes = static_cast<double>(vision.sightCounts().passes); passes > 0.0) {
					state.counters["shapes/all"] = static_cast<double>(vision.buildCount() - shapesBefore) / passes;
					state.counters["shapes/polygon"] = static_cast<double>(vision.polygonBuildCount() - polygonsBefore) / passes;
				}
			}
		}

		void BM_WholeGame(benchmark::State& state) {
			playWith(state, 0);
		}
		void BM_WholeGameWithRooms(benchmark::State& state) {
			playWith(state, static_cast<std::size_t>(state.range(3)));
		}

	} // namespace

	BENCHMARK(BM_WholeGame)
		->ArgNames({"colonists", "deer", "speed"})
		->ArgsProduct({{1, 10, 30, 50}, {0}, {1, 10}})
		->ArgsProduct({{1}, {30, 100, 300}, {1, 10}})
		->Iterations(1)
		->UseManualTime()
		->Unit(benchmark::kMillisecond);
	BENCHMARK(BM_WholeGameWithRooms)
		->ArgNames({"colonists", "deer", "speed", "rooms"})
		->ArgsProduct({{10, 30, 50}, {0}, {1, 3, 10}, {8}})
		->Iterations(1)
		->UseManualTime()
		->Unit(benchmark::kMillisecond);

} // namespace world_sim
