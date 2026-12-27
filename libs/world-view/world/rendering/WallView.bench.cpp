// Wall view builds at the reference level (walls-with-height 7.7): one wall, a base like the town perf view's, one
// room's rebuild, a house a hair off square, one wall of a block of rooms coming to another height step, a door that
// opens or shuts, and that block's view.

#include "world/rendering/WallView.h"
#include <construction/ConstructionPoints.test.h>
#include "world/rendering/WallViews.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallShape.h>
#include <core/Vec2i64.h>
#include <ecs/World.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/systems/DoorSystem.h>

#include <benchmark/benchmark.h>
#include <test-support/RepoRoot.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <vector>
#include <construction/StructureFrame.h>

namespace {

	using geometry::Vec2i64;

	struct Setup {
		Setup() {
			assets::ConstructionRegistry::Get().clear();
			assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string());
			config = *assets::readViewConfig(test_support::repoRoot() / "assets" / "config", "rendering/view.xml").config;
		}
		assets::ViewConfig config;
	};

	Setup& setup() {
		static Setup instance;
		return instance;
	}

	Vec2i64 turned(double x, double y, double centreX, double centreY, double degrees) {
		const double radians = degrees * std::numbers::pi / 180.0;
		return {
			static_cast<std::int64_t>(std::llround((centreX + x * std::cos(radians) - y * std::sin(radians)) * 1000.0)),
			static_cast<std::int64_t>(std::llround((centreY + x * std::sin(radians) + y * std::cos(radians)) * 1000.0)),
		};
	}

	construction::SegmentId builtWall(construction::ConstructionWorld& world, Vec2i64 from, Vec2i64 to) {
		const construction::SegmentCommitResult result =
			world.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, world.version());
		world.setSegmentState(result.id, construction::FoundationState::Built);
		return result.id;
	}

	/// A room per cell of a 15 m lattice, as the town view's base: sizes and turns by rank, a built door in each south wall.
	void buildBase(construction::ConstructionWorld& world, int buildings) {
		constexpr std::array<double, 6> kTurns = {0.0, 17.0, 31.0, 52.0, 63.0, 74.0};
		const int						side = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(buildings))));
		for (int rank = 0; rank < buildings; ++rank) {
			const double centreX = (rank % side) * 15.0;
			const double centreY = (rank / side) * 15.0;
			const double halfWidth = 2.5 + (rank % 3) * 0.5;
			const double halfDepth = 2.0 + (rank % 2) * 0.5;
			const double turn = (rank % 2 == 0) ? 0.0 : kTurns[static_cast<std::size_t>((rank / 2) % 5 + 1)];
			const std::array<Vec2i64, 4> corners = {
				turned(-halfWidth, -halfDepth, centreX, centreY, turn),
				turned(halfWidth, -halfDepth, centreX, centreY, turn),
				turned(halfWidth, halfDepth, centreX, centreY, turn),
				turned(-halfWidth, halfDepth, centreX, centreY, turn),
			};
			construction::SegmentId south = construction::kInvalidSegment;
			for (std::size_t corner = 0; corner < 4; ++corner) {
				const construction::SegmentId segment = builtWall(world, corners[corner], corners[(corner + 1) % 4]);
				south = corner == 2 ? segment : south;
			}
			const construction::OpeningId door = world.addOpening(south, 0.5F, "Door", "Wood", "Regular");
			world.setOpeningState(door, construction::FoundationState::Built);
		}
	}

	worldview::WallBuild buildOf(const construction::WallGraphShape& shape) {
		worldview::WallBuild build;
		build.shape = shape;
		std::vector<std::uint16_t> steps(shape.built.begin(), shape.built.end());
		build.regions = construction::wallRegions(shape, steps);
		build.config = setup().config;
		build.wallLift = worldview::wallLiftFor(worldview::WallLook::ShortWalls, setup().config);
		build.wallHeightMeters = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		build.segmentColors.assign(shape.segments.size(), cedar::Color{0.6F, 0.45F, 0.3F, 1.0F});
		for (const construction::WallNotchSpec& notch : shape.notches) {
			build.openings.push_back({.window = !notch.door, .color = cedar::Color{0.4F, 0.3F, 0.2F, 1.0F}});
		}
		build.openingStyle = assets::ConstructionRegistry::Get().rendering().opening;
		build.strips = std::make_shared<const assets::StripCut>(worldview::wallStripCut(shape, setup().config));
		return build;
	}

	/// The mean size of the views of `builds`, as counters: what a view costs to hold and to draw.
	void countViews(benchmark::State& state, const std::vector<worldview::WallBuild>& builds) {
		double vertices = 0.0;
		double triangles = 0.0;
		for (const worldview::WallBuild& build : builds) {
			for (const worldview::WallViewChunk& chunk : worldview::buildWallView(build).chunks) {
				vertices += static_cast<double>(chunk.mesh.vertices.size());
				triangles += static_cast<double>(chunk.mesh.indices.size() / 3);
			}
		}
		const auto views = static_cast<double>(builds.size());
		state.counters["verticesPerView"] = vertices / views;
		state.counters["trianglesPerView"] = triangles / views;
	}

	void oneWallAtFortyFiveDegrees(benchmark::State& state) {
		construction::ConstructionWorld world;
		builtWall(world, {0, 0}, {7071, 7071});
		const worldview::WallBuild build = buildOf(construction::wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), setup().config.walls.taperFraction).front());
		for (auto _ : state) {
			benchmark::DoNotOptimize(worldview::buildWallView(build));
		}
		countViews(state, {build});
	}
	BENCHMARK(oneWallAtFortyFiveDegrees)->Unit(benchmark::kMicrosecond);

	void sixtyBuildingBaseViews(benchmark::State& state) {
		construction::ConstructionWorld world;
		buildBase(world, 60);
		for (auto _ : state) {
			auto views = std::make_unique<worldview::WallViews>();
			views->sync({.world = world, .config = setup().config, .viewRevision = 1, .renderingRevision = 1});
			benchmark::DoNotOptimize(views->report());
		}
		std::vector<worldview::WallBuild> builds;
		for (const construction::WallGraphShape& shape : construction::wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), setup().config.walls.taperFraction)) {
			builds.push_back(buildOf(shape));
		}
		countViews(state, builds);
	}
	BENCHMARK(sixtyBuildingBaseViews)->Unit(benchmark::kMillisecond);

	void oneRegionRebuild(benchmark::State& state) {
		construction::ConstructionWorld world;
		buildBase(world, 1);
		const worldview::WallBuild build = buildOf(construction::wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), setup().config.walls.taperFraction).front());
		for (auto _ : state) {
			benchmark::DoNotOptimize(worldview::buildWallView(build));
		}
		countViews(state, {build});
	}
	BENCHMARK(oneRegionRebuild)->Unit(benchmark::kMicrosecond);

	/// A house of 40 by 60 m turned a little off square, cut and built: its sides are cut each 2 mm they lean by. The turn
	/// is in thousandths of a degree.
	void houseNearSquare(benchmark::State& state) {
		construction::ConstructionWorld	   world;
		const double					   turn = static_cast<double>(state.range(0)) / 1000.0;
		const std::array<Vec2i64, 4> corners = {turned(-20, -30, 0, 0, turn), turned(20, -30, 0, 0, turn), turned(20, 30, 0, 0, turn), turned(-20, 30, 0, 0, turn)};
		for (std::size_t corner = 0; corner < corners.size(); ++corner) {
			builtWall(world, corners[corner], corners[(corner + 1) % corners.size()]);
		}
		worldview::WallBuild build = buildOf(construction::wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), setup().config.walls.taperFraction).front());
		for (auto _ : state) {
			build.strips = std::make_shared<const assets::StripCut>(worldview::wallStripCut(build.shape, setup().config));
			benchmark::DoNotOptimize(worldview::buildWallView(build));
		}
		countViews(state, {build});
	}
	BENCHMARK(houseNearSquare)->Arg(0)->Arg(10)->Arg(100)->Arg(1000)->Unit(benchmark::kMicrosecond);

	/// A block of `across` by `down` rooms 4 m square that share their walls: one connected graph of
	/// across * (down + 1) + down * (across + 1) walls, one of them a blueprint, and with `doors` a built door in the
	/// middle of each of the others. Returns the blueprint.
	construction::SegmentId buildBlock(construction::ConstructionWorld& world, std::int64_t across, std::int64_t down, bool doors = false) {
		construction::SegmentId worked = construction::kInvalidSegment;
		for (std::int64_t row = 0; row <= down; ++row) {
			for (std::int64_t column = 0; column < across; ++column) {
				worked = builtWall(world, {column * 4000, row * 4000}, {(column + 1) * 4000, row * 4000});
			}
		}
		for (std::int64_t column = 0; column <= across; ++column) {
			for (std::int64_t row = 0; row < down; ++row) {
				builtWall(world, {column * 4000, row * 4000}, {column * 4000, (row + 1) * 4000});
			}
		}
		if (doors) {
			std::vector<construction::SegmentId> walls;
			for (const auto& segment : world.segments()) {
				if (segment.id != worked) {
					walls.push_back(segment.id);
				}
			}
			for (const construction::SegmentId wall : walls) {
				world.setOpeningState(world.addOpening(wall, 0.5F, "Door", "Wood", "Regular"), construction::FoundationState::Built);
			}
		}
		world.setSegmentState(worked, construction::FoundationState::Blueprint);
		return worked;
	}

	/// Section 9: one wall of a block of rooms coming to another height step, as a frame takes it on the main thread:
	/// the graph's steps read, its levels keyed, its regions cut, its reference view asked of the builder, and the
	/// frame ended, which hands the request to the builder's thread. oneBlockView times the build itself.
	void oneStepChange(benchmark::State& state) {
		construction::ConstructionWorld world;
		const construction::SegmentId	worked = buildBlock(world, state.range(0), state.range(1));
		ecs::World				 entities;
		const ecs::EntityID		 entity = entities.createEntity();
		ecs::StructureBlueprint& work = entities.addComponent<ecs::StructureBlueprint>(entity);
		work.phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
		work.workTotal = 100.0F;
		world.setSegmentEntity(worked, entity);

		worldview::WallViews		  views;
		const worldview::WallViewsSync input{.world = world, .entities = &entities, .config = setup().config, .viewRevision = 1, .renderingRevision = 1};
		views.sync(input);
		bool higher = false;
		for (auto _ : state) {
			higher = !higher;
			work.workDone = higher ? 60.0F : 40.0F;
			views.sync(input);
			views.endFrame();
		}
		const worldview::WallViewsReport report = views.report();
		state.counters["walls"] = static_cast<double>(report.graphs.front().segments);
		state.counters["graphs"] = static_cast<double>(report.graphs.size());
	}
	BENCHMARK(oneStepChange)->Args({4, 4})->Args({6, 18})->Unit(benchmark::kMillisecond);

	/// A door of a base of `range` buildings, one each, opens or shuts, on the frame's thread: which doors show open read
	/// again, and no view keyed or built (section 7.10).
	void oneDoorToggle(benchmark::State& state) {
		construction::ConstructionWorld world;
		buildBase(world, static_cast<int>(state.range(0)));
		const construction::OpeningId door = world.openings().front().id;
		ecs::World					  entities;
		ecs::DoorSystem&			  doors = entities.registerSystem<ecs::DoorSystem>();
		doors.setConstructionWorld(&world);
		worldview::WallViews		  views;
		const worldview::WallViewsSync input{.world = world, .entities = &entities, .config = setup().config, .viewRevision = 1, .renderingRevision = 1};
		views.sync(input);
		const std::uint64_t built = views.report().viewBuilds;
		bool				open = false;
		for (auto _ : state) {
			state.PauseTiming();
			open = !open;
			world.setDoorSetting(door, open ? construction::DoorSetting::AlwaysOpen : construction::DoorSetting::LockedClosed);
			entities.update(1.0F / 60.0F);
			state.ResumeTiming();
			views.sync(input);
		}
		state.counters["viewsBuilt"] = static_cast<double>(views.report().viewBuilds - built);
	}
	BENCHMARK(oneDoorToggle)->Arg(60)->Unit(benchmark::kMicrosecond);

	/// The view of the same block as oneStepChange's, its blueprint a wireframe: what the builder's thread does for one step.
	void blockView(benchmark::State& state, bool doors) {
		construction::ConstructionWorld world;
		buildBlock(world, state.range(0), state.range(1), doors);
		const worldview::WallBuild build = buildOf(construction::wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), setup().config.walls.taperFraction).front());
		for (auto _ : state) {
			benchmark::DoNotOptimize(worldview::buildWallView(build));
		}
		state.counters["walls"] = static_cast<double>(build.shape.segments.size());
	}
	void oneBlockView(benchmark::State& state) {
		blockView(state, false);
	}
	BENCHMARK(oneBlockView)->Args({4, 4})->Args({6, 18})->Unit(benchmark::kMillisecond);
	/// The same with a door in every wall.
	void oneBlockViewWithDoors(benchmark::State& state) {
		blockView(state, true);
	}
	BENCHMARK(oneBlockViewWithDoors)->Args({4, 4})->Args({6, 18})->Unit(benchmark::kMillisecond);

	/// One connected graph: a staircase of `walls` walls 1.5 m long, each at a right angle to the last, an even count.
	/// With `sharpEnd` one more wall leaves its last vertex 20 degrees off the last wall, so the whole region takes the
	/// clipped path (section 5.3 step 4).
	worldview::WallBuild staircaseBuild(std::int64_t walls, bool sharpEnd) {
		construction::ConstructionWorld world;
		Vec2i64							at{0, 0};
		for (std::int64_t step = 0; step < walls; ++step) {
			const Vec2i64 next = (step % 2 == 0) ? Vec2i64{at.x + 1500, at.y} : Vec2i64{at.x, at.y + 1500};
			builtWall(world, at, next);
			at = next;
		}
		if (sharpEnd) {
			builtWall(world, at, {at.x + 513, at.y - 1410});
		}
		return buildOf(construction::wallGraphShapes(world, construction::piecesInReach(world, construction::test::landingFrame()), setup().config.walls.taperFraction).front());
	}

	/// A graph's build time should grow with its walls, not their square.
	void oneConnectedGraph(benchmark::State& state) {
		const worldview::WallBuild build = staircaseBuild(state.range(0), false);
		for (auto _ : state) {
			benchmark::DoNotOptimize(worldview::buildWallView(build));
		}
		state.SetComplexityN(state.range(0));
	}
	BENCHMARK(oneConnectedGraph)->Arg(100)->Arg(200)->Arg(400)->Arg(800)->Unit(benchmark::kMillisecond)->Complexity();

	/// The same with one sharp join: clipping one join should not cost the rest of the graph its square either.
	void oneConnectedGraphWithASharpJoin(benchmark::State& state) {
		const worldview::WallBuild build = staircaseBuild(state.range(0), true);
		for (auto _ : state) {
			benchmark::DoNotOptimize(worldview::buildWallView(build));
		}
		state.SetComplexityN(state.range(0));
	}
	BENCHMARK(oneConnectedGraphWithASharpJoin)->Arg(100)->Arg(200)->Arg(400)->Arg(800)->Unit(benchmark::kMillisecond)->Complexity();

} // namespace
