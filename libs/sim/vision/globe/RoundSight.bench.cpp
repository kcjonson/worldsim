// What colonists see and have seen, in a flat number for the whole map as today and on the round planet, by the same walks:
// each tick's looks (what is near, the look, its rim), the feed, and the record's update.
//
// The first argument is 0 for the flat classes and 1 for the round ones.

#include "../GeometryIndex.h"
#include "../PlacedOccluderIndex.h"
#include "../SeenArea.h"
#include "../SightBody.h"
#include "../SightFeed.h"
#include "PlacedSight.h"
#include "SeenArea.h"
#include "SightFeed.h"
#include "WallSight.h"

#include <construction/ConstructionPoints.test.h>

#include <assets/ConstructionRegistry.h>
#include <visibility/ForestShape.h>
#include <visibility/SightClip.h>
#include <visibility/Visibility.h>

#include <benchmark/benchmark.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include <malloc.h>
#endif

namespace {

	using geometry::OccluderSegment;
	using geometry::Ring;
	using geometry::Vec2i64;
	using geometry::globe::Frame;
	using vision::SightRanges;

	constexpr std::int64_t kSightMm = 30'000;
	constexpr std::int64_t kSlackMm = 700;
	constexpr std::int64_t kStepMm = 500;
	constexpr int		   kLookEveryTicks = 5;

	struct Tree {
		Vec2i64 at;
		Ring	shape; // round `at`
	};

	// The same trees and walls for both.
	struct Scene {
		std::vector<Tree>								  trees;
		construction::ConstructionWorld					  world;
		std::vector<std::vector<construction::SegmentId>> structures;

		void addTrees(std::int64_t halfExtent, std::size_t count) {
			std::mt19937 random(1'723);
			for (std::size_t tree = 0; tree < count; ++tree) {
				const auto coordinate = [&] {
					return static_cast<std::int64_t>(random() % static_cast<std::uint32_t>(2 * halfExtent)) - halfExtent;
				};
				const std::int64_t half = tree % 40 == 0 ? 700 : 140 + static_cast<std::int64_t>(random() % 160);
				trees.push_back({{coordinate(), coordinate()}, {{-half, -half}, {half, -half}, {half, half}, {-half, half}}});
			}
		}

		// Houses of two rooms, 14 m apart, a door in the front and one between the rooms.
		void addTown(int across) {
			assets::ConstructionRegistry::Get().clear();
			assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets/config/construction").string());
			for (int row = 0; row < across; ++row) {
				for (int column = 0; column < across; ++column) {
					const Vec2i64 low{(2 * column - across) * 7'000 + 1'500, (2 * row - across) * 7'000 + 1'500};
					auto&		  walls = structures.emplace_back();
					const auto	  wall = [&](Vec2i64 from, Vec2i64 to, bool hasDoor) {
						   const auto made = world.commitSegment(
							   construction::test::at(low + from),
							   construction::test::at(low + to),
							   "Wood",
							   "Standard",
							   construction::kInvalidFoundation,
							   world.version()
						   );
						   for (const construction::SegmentId id : made.createdSegments) {
							   world.setSegmentState(id, construction::FoundationState::Built);
							   walls.push_back(id);
						   }
						   if (hasDoor) {
							   world.setOpeningState(
								   world.addOpening(made.id, 0.5F, "Door", "Wood", "Regular"), construction::FoundationState::Built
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
	};

	const geometry::ForestTunables& forest() {
		static const geometry::ForestTunables tunables = vision::SightTunables{}.forest();
		return tunables;
	}

	SightRanges rangesOf(const Vec2i64& eye, const std::vector<geometry::ForestBody>& bodies) {
		if (bodies.empty()) {
			SightRanges ranges{};
			ranges.fill(kSightMm);
			return ranges;
		}
		return geometry::forestRanges(eye, kSightMm, kSightMm, bodies, forest());
	}

	// One look, as VisionSystem has it.
	struct Look {
		std::uint64_t				   revision = 0;
		SightRanges					   ranges{};
		std::vector<vision::SightBody> bodies;
		Ring						   polygon;
		bool						   hasWalls = false;
	};

	void
	finish(Look& look, const Vec2i64& eye, const std::vector<OccluderSegment>& occluders, const std::vector<geometry::ForestBody>& trees) {
		look.ranges = rangesOf(eye, trees);
		look.polygon.clear();
		if (!occluders.empty()) {
			const Ring hard = geometry::computeVisibilityPolygon(eye, kSightMm + kSlackMm, occluders);
			look.polygon =
				vision::cutByForest(
					hard, eye, geometry::forestShape(eye, look.ranges), vision::tagShadowEdges(hard, eye, look.bodies), look.bodies
				)
					.polygon;
		}
		++look.revision;
	}

	// The seen record's own looks between two of his.
	Ring sweptLook(const Vec2i64& eye, const std::vector<OccluderSegment>& occluders, const SightRanges& ranges) {
		return geometry::starClippedToConvex(
			geometry::computeVisibilityPolygon(eye, kSightMm + kSlackMm, occluders), eye, geometry::forestShape(eye, ranges)
		);
	}

	class Flat {
	  public:
		explicit Flat(const Scene& scene) {
			geometry::nav::RingId next = 1;
			for (const Tree& tree : scene.trees) {
				Ring outline;
				for (const Vec2i64& corner : tree.shape) {
					outline.push_back(tree.at + corner);
				}
				placed.add(next++, outline, "Tree", 0);
			}
			walls.setConstructionWorld(&scene.world);
			walls.rebuildIfStale();
			seen.setSightBuilder([this](const Vec2i64& eye, std::int64_t, const SightRanges& rim) {
				std::vector<vision::SightBody>	  bodies;
				std::vector<geometry::ForestBody> trees;
				gather(eye, trees, nullptr);
				SightRanges ranges = rangesOf(eye, trees);
				std::ranges::transform(ranges, rim, ranges.begin(), [](auto first, auto second) { return std::min(first, second); });
				return vision::SeenArea::BuiltSight{sweptLook(eye, occluders, ranges), ranges};
			});
		}

		struct Watcher {
			Vec2i64			  eye{0, 0};
			Look			  look;
			vision::SightFeed feed;
		};

		bool isInWall(const Vec2i64& at) const { return walls.insideSolid(at); }

		void look(Watcher& watcher, const Vec2i64& at) {
			watcher.eye = at;
			watcher.look.bodies.clear();
			std::vector<geometry::ForestBody> trees;
			gather(at, trees, &watcher.look);
			finish(watcher.look, at, occluders, trees);
		}

		void follow(Watcher& watcher, std::uint64_t id, const Vec2i64& at) {
			watcher.feed.follow(
				seen,
				id,
				at,
				{.buildRevision = watcher.look.revision,
				 .polygonRevision = watcher.look.revision,
				 .eye = watcher.eye,
				 .sightMm = kSightMm,
				 .ranges = &watcher.look.ranges,
				 .polygon = watcher.look.polygon.empty() ? nullptr : &watcher.look.polygon,
				 .opaqueWallInReach = watcher.look.hasWalls},
				vision::legToleranceMm(vision::SightTunables{}.softLegToleranceMm, 1.0),
				vision::SightTunables{}.rimEaseMm
			);
		}

		vision::SeenArea seen;

	  private:
		void gather(const Vec2i64& eye, std::vector<geometry::ForestBody>& trees, Look* look) {
			walls.queryFacingOccluders(eye, kSightMm + kSlackMm, occluders);
			placed.within(eye, kSightMm + kSlackMm, near);
			for (const vision::PlacedOccluder* tree : near) {
				trees.push_back({tree->centre, geometry::forestWidthFactor(tree->perimeterMm, forest()), geometry::kFractionOne});
				const auto corners = static_cast<std::uint32_t>(tree->outline.size());
				if (tree->kind == vision::BodyKind::Opaque) {
					for (std::uint32_t corner = 0; corner < corners; ++corner) {
						occluders.push_back({tree->outline[corner], tree->outline[(corner + 1) % corners]});
					}
				}
			}
			if (look == nullptr) {
				return;
			}
			walls.bodiesWithin(eye, kSightMm, nearWalls);
			look->hasWalls = !nearWalls.empty();
			for (const std::size_t index : nearWalls) {
				const auto& wall = walls.bodies()[index];
				look->bodies.push_back(
					{.source = vision::SightBody::Source::Wall,
					 .kind = wall.kind,
					 .id = index,
					 .edges = wall.edges,
					 .previousEdge = wall.previousEdge,
					 .faces = wall.faces,
					 .diameterMm = wall.diameterMm,
					 .centre = wall.centre}
				);
			}
			for (const vision::PlacedOccluder* tree : near) {
				vision::SightBody& body = look->bodies.emplace_back();
				body.kind = tree->kind;
				body.id = tree->serial;
				body.diameterMm = tree->diameterMm;
				body.centre = tree->centre;
				body.defName = tree->defName;
				const auto corners = static_cast<std::uint32_t>(tree->outline.size());
				for (std::uint32_t corner = 0; corner < corners; ++corner) {
					body.edges.push_back({tree->outline[corner], tree->outline[(corner + 1) % corners]});
					body.previousEdge.push_back((corner + corners - 1) % corners);
				}
				if (body.kind == vision::BodyKind::Opaque) {
					body.faces = vision::facesOf(body.edges, body.previousEdge);
				}
			}
		}

		ecs::GeometryIndex						   walls;
		vision::PlacedOccluderIndex				   placed;
		std::vector<OccluderSegment>			   occluders;
		std::vector<const vision::PlacedOccluder*> near;
		std::vector<std::size_t>				   nearWalls;
	};

	class Round {
	  public:
		explicit Round(const Scene& scene)
			: planet(637'100'000),
			  ground(planet, geometry::globe::placeAtLatitudeLongitude(planet, 50.0, 20.0)),
			  bodies(planet),
			  walls(planet, bodies),
			  placed(planet, bodies),
			  seen(planet) {
			std::int64_t kind = 0;
			for (const Tree& tree : scene.trees) {
				placed.add({ground.toPlace(tree.at), kind++}, {&tree.shape, 1}, "Tree", 0);
			}
			const auto	  built = construction::openingGapsBySegment(scene.world, {.builtOnly = true});
			const auto	  all = construction::openingGapsBySegment(scene.world, {});
			std::uint64_t key = 0;
			for (const std::vector<construction::SegmentId>& structure : scene.structures) {
				std::vector<vision::globe::BuiltWall> standing;
				for (const construction::SegmentId id : structure) {
					// A wall another one joins has been cut in two.
					if (const construction::WallSegment* wall = scene.world.getSegment(id)) {
						standing.push_back(
							{id,
							 construction::test::millimeters(scene.world.getVertex(wall->v0)->point),
							 construction::test::millimeters(scene.world.getVertex(wall->v1)->point)}
						);
					}
				}
				walls.set(key++, ground, vision::globe::structureOutline(planet, ground, scene.world, standing, built, all));
			}
			seen.setSightBuilder([this](const Frame& eye, std::int64_t, const SightRanges& rim) {
				std::vector<geometry::ForestBody> trees;
				const auto						  occluders = gather(eye, trees, nullptr);
				SightRanges						  ranges = rangesOf({0, 0}, trees);
				std::ranges::transform(ranges, rim, ranges.begin(), [](auto first, auto second) { return std::min(first, second); });
				return vision::globe::SeenArea::BuiltSight{sweptLook({0, 0}, occluders, ranges), ranges};
			});
		}

		struct Watcher {
			std::optional<Frame>	 eye;
			Look					 look;
			vision::globe::SightFeed feed;
		};

		bool isInWall(const Vec2i64& at) const { return bodies.insideSolid(ground.toPlace(at)); }

		void look(Watcher& watcher, const Vec2i64& at) {
			watcher.eye.emplace(planet, ground.toPlace(at));
			watcher.look.bodies.clear();
			std::vector<geometry::ForestBody> trees;
			const auto						  occluders = gather(*watcher.eye, trees, &watcher.look);
			finish(watcher.look, {0, 0}, occluders, trees);
		}

		void follow(Watcher& watcher, std::uint64_t id, const Vec2i64& at) {
			watcher.feed.follow(
				seen,
				id,
				Frame(planet, ground.toPlace(at)),
				{.buildRevision = watcher.look.revision,
				 .polygonRevision = watcher.look.revision,
				 .eye = &*watcher.eye,
				 .sightMm = kSightMm,
				 .ranges = &watcher.look.ranges,
				 .polygon = watcher.look.polygon.empty() ? nullptr : &watcher.look.polygon,
				 .opaqueWallInReach = watcher.look.hasWalls},
				vision::legToleranceMm(vision::SightTunables{}.softLegToleranceMm, 1.0),
				vision::SightTunables{}.rimEaseMm
			);
		}

	  private:
		geometry::globe::Planet		 planet;
		Frame						 ground;
		geometry::globe::SightBodies bodies;
		vision::globe::WallSight	 walls;
		vision::globe::PlacedSight	 placed;

	  public:
		vision::globe::SeenArea seen;

	  private:
		std::vector<OccluderSegment> gather(const Frame& eye, std::vector<geometry::ForestBody>& trees, Look* look) {
			placed.within(eye, kSightMm + kSlackMm, near);
			for (const vision::globe::PlacedOccluder* tree : near) {
				trees.push_back(tree->forestBody(eye, geometry::kFractionOne, forest()));
			}
			if (look != nullptr) {
				const std::vector<std::int32_t> nearWalls = walls.within(eye, kSightMm);
				look->hasWalls = !nearWalls.empty();
				for (const std::int32_t wall : nearWalls) {
					look->bodies.push_back(walls.sightBody(wall, eye));
				}
				for (const vision::globe::PlacedOccluder* tree : near) {
					look->bodies.push_back(tree->sightBody(eye, geometry::kFractionOne));
				}
			}
			return bodies.facing(eye, kSightMm + kSlackMm).edges;
		}

		std::vector<const vision::globe::PlacedOccluder*> near;
	};

	// Bytes in use on the program's heap, its blocks' own overhead left out.
	std::int64_t heapBytes() {
		std::int64_t bytes = 0;
#ifdef _WIN32
		_HEAPINFO entry{};
		while (_heapwalk(&entry) == _HEAPOK) {
			bytes += entry._useflag == _USEDENTRY ? static_cast<std::int64_t>(entry._size) : 0;
		}
#endif
		return bytes;
	}

	// How long each step of the record's update takes.
	template <typename Area>
	struct Phases : Area::TickPhaseListener {
		using Phase = typename Area::TickPhase;
		std::map<Phase, double>				  milliseconds;
		std::optional<Phase>				  running;
		std::chrono::steady_clock::time_point since;

		void phaseBegins(Phase phase) override {
			const auto now = std::chrono::steady_clock::now();
			if (running.has_value()) {
				milliseconds[*running] += std::chrono::duration<double, std::milli>(now - since).count();
			}
			running = phase == Phase::End ? std::nullopt : std::optional(phase);
			since = now;
		}
	};

	struct Crew {
		int			 watchers = 1;
		int			 ticks = 3'000;
		std::int64_t paceMm = 133; // a tick: 8 m/s, four times a colonist's walk
		std::int64_t turnBackMm = 60'000;
	};

	template <typename Ground>
	void walk(benchmark::State& state, const Scene& scene, const Crew& crew) {
		using Clock = std::chrono::steady_clock;
		for ([[maybe_unused]] auto turn : state) {
			auto			   ground = std::make_unique<Ground>(scene);
			const std::int64_t heapBefore = heapBytes();
			struct Walker {
				typename Ground::Watcher watcher;
				Vec2i64					 at{0, 0};
				Vec2i64					 lookedAt{0, 0};
				double					 heading = 0.0;
			};
			std::vector<Walker> walkers(static_cast<std::size_t>(crew.watchers));
			std::mt19937		random(7);
			const auto			share = [&] {
				 return static_cast<double>(random() % 10'000) / 10'000.0;
			};
			for (Walker& walker : walkers) {
				const double angle = share() * 2.0 * std::numbers::pi;
				walker.at = {std::llround(20'000.0 * std::cos(angle)), std::llround(20'000.0 * std::sin(angle))};
				walker.heading = share() * 2.0 * std::numbers::pi;
			}
			using Area = std::remove_cvref_t<decltype(ground->seen)>;
			Phases<Area> phases;
			ground->seen.setPhaseListener(&phases);
			std::vector<double> ticks;
			double				looking = 0.0;
			double				feeding = 0.0;
			for (int tick = 0; tick < crew.ticks; ++tick) {
				for (Walker& walker : walkers) {
					if (tick % 240 == 0) {
						walker.heading += (share() - 0.5) * 2.0;
					}
					if (std::max(std::abs(walker.at.x), std::abs(walker.at.y)) > crew.turnBackMm) {
						walker.heading = std::atan2(static_cast<double>(-walker.at.y), static_cast<double>(-walker.at.x));
					}
					const auto pace = static_cast<double>(crew.paceMm);
					walker.at =
						walker.at + Vec2i64{std::llround(pace * std::cos(walker.heading)), std::llround(pace * std::sin(walker.heading))};
				}
				const auto start = Clock::now();
				for (std::size_t index = 0; index < walkers.size(); ++index) {
					Walker&		  walker = walkers[index];
					const Vec2i64 moved = walker.at - walker.lookedAt;
					const bool	  isDue = tick % kLookEveryTicks == 0 && moved.x * moved.x + moved.y * moved.y >= kStepMm * kStepMm;
					if ((isDue || walker.watcher.look.revision == 0) && !ground->isInWall(walker.at)) {
						ground->look(walker.watcher, walker.at);
						walker.lookedAt = walker.at;
					}
				}
				const auto looked = Clock::now();
				looking += std::chrono::duration<double, std::milli>(looked - start).count();
				for (std::size_t index = 0; index < walkers.size(); ++index) {
					if (walkers[index].watcher.look.revision > 0) {
						ground->follow(walkers[index].watcher, index + 1, walkers[index].at);
					}
				}
				feeding += std::chrono::duration<double, std::milli>(Clock::now() - looked).count();
				ground->seen.update();
				ticks.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
			}
			double whole = 0.0;
			for (const double tick : ticks) {
				whole += tick;
			}
			std::ranges::sort(ticks);
			state.SetIterationTime(whole / 1'000.0);
			state.counters["msTick"] = whole / static_cast<double>(ticks.size());
			state.counters["p50"] = ticks[ticks.size() / 2];
			state.counters["p99"] = ticks[ticks.size() * 99 / 100];
			state.counters["most"] = ticks.back();
			const auto each = [&](double milliseconds) {
				return milliseconds / static_cast<double>(ticks.size());
			};
			using Phase = typename Area::TickPhase;
			state.counters["looks"] = each(looking);
			state.counters["feed"] = each(feeding);
			state.counters["tests"] = each(phases.milliseconds[Phase::Tests]);
			state.counters["cuts"] = each(phases.milliseconds[Phase::Cuts]);
			state.counters["patch"] = each(phases.milliseconds[Phase::Patch]);
			state.counters["sweeps"] = each(phases.milliseconds[Phase::Sweeps]);
			if constexpr (requires { Phase::Widths; }) {
				state.counters["widths"] = each(phases.milliseconds[Phase::Widths]);
			}
			state.counters["pending"] = static_cast<double>(ground->seen.shapesPending());
			state.counters["rings"] = static_cast<double>(ground->seen.ringsRegistered());
			state.counters["MB"] = static_cast<double>(heapBytes() - heapBefore) / (1024.0 * 1024.0);
		}
	}

	void walkEither(benchmark::State& state, const Scene& scene, const Crew& crew) {
		if (state.range(0) == 0) {
			walk<Flat>(state, scene, crew);
		} else {
			walk<Round>(state, scene, crew);
		}
	}

	void BM_SightTickForest(benchmark::State& state) {
		Scene scene;
		scene.addTrees(130'000, 5'000);
		walkEither(state, scene, {.watchers = static_cast<int>(state.range(1)), .turnBackMm = 90'000});
	}

	// Short: with one watcher the flat mesh breaks at its 2,873rd piece, and at the 1,257th tick its widths never come back.
	void BM_SightTickTown(benchmark::State& state) {
		Scene scene;
		scene.addTown(8);
		walkEither(state, scene, {.watchers = static_cast<int>(state.range(1)), .ticks = 1'000});
	}

	// As far, at a colonist's walk: 2 m/s, 60 ticks a second.
	void BM_SightTickTownWalk(benchmark::State& state) {
		Scene scene;
		scene.addTown(8);
		walkEither(state, scene, {.watchers = static_cast<int>(state.range(1)), .ticks = 4'000, .paceMm = 33});
	}

	// Twenty kilometres over open ground with a tree here and there, never turned back.
	void BM_SightLongWalk(benchmark::State& state) {
		Scene scene;
		scene.addTrees(500'000, 3'000);
		walkEither(state, scene, {.watchers = 1, .ticks = 60'000, .paceMm = 333, .turnBackMm = 1'000'000'000});
	}

} // namespace

BENCHMARK(BM_SightTickForest)->ArgsProduct({{0, 1}, {1, 12, 40}})->Iterations(1)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_SightTickTown)->ArgsProduct({{0, 1}, {1, 12, 40}})->Iterations(1)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_SightTickTownWalk)->ArgsProduct({{0, 1}, {1, 12, 40}})->Iterations(1)->UseManualTime()->Unit(benchmark::kMillisecond);
BENCHMARK(BM_SightLongWalk)->Arg(0)->Arg(1)->Iterations(1)->UseManualTime()->Unit(benchmark::kMillisecond);
