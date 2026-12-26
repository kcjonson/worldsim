// Per-frame CPU cost of the world 2.5D depth stream: WorldDepthGather::gather on a view whose chunks
// don't change between frames, so each frame culls every chunk's cached sorted statics, sorts the
// dynamic entities, and merges the stretches. Half the statics are tall occluders, the stream's
// share; the rest are short flora the gather skips. Run at 1k, 10k, and 34k statics (the observed
// dense zoom-out), over 100 x 60 m where three chunks meet, with 64 actors.

#include "assets/placement/WorldDepthSort.h"

#include "assets/AssetRegistry.h"
#include "assets/placement/PlacementExecutor.h"
#include "assets/placement/RenderContext.h"
#include "world/camera/WorldCamera.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <benchmark/benchmark.h>

#include <cstdint>
#include <map>
#include <random>
#include <utility>
#include <vector>

namespace {

	using assets::PlacedEntity;

	constexpr int kMinEntities = 1000;
	constexpr int kMidEntities = 10000;
	constexpr int kMaxEntities = 34000;

	constexpr float kWidth = 100.0F; // inside a 1920 x 1080 view at 16 px/m
	constexpr float kHeight = 60.0F;
	constexpr int	kActors = 64;

	struct Scene {
		assets::PlacementExecutor				   executor{assets::AssetRegistry::Get()};
		std::vector<world::ChunkCoordinate>		   viewChunks;
		std::vector<assets::EntitySprite>		   actors;
		world::WorldCamera						   camera;
	};

	// A corner of the origin's chunk.
	world::WorldPoint middle() {
		return world::WorldGrid::active().outline(world::test::origin().chunk()).front();
	}

	void fill(Scene& scene, int statics) {
		std::mt19937						  rng(1234567U);
		std::uniform_real_distribution<float> unit(0.0F, 1.0F);
		std::uniform_real_distribution<float> foot(0.0F, 0.6F);
		std::map<world::ChunkCoordinate, assets::AsyncChunkPlacementResult> byChunk;
		for (int index = 0; index < statics; ++index) {
			const world::WorldPoint point = middle() + glm::vec2{(unit(rng) - 0.5F) * kWidth, (unit(rng) - 0.5F) * kHeight};
			PlacedEntity			entity;
			entity.defName = "Tree";
			entity.offset = assets::ChunkOffset::of(point);
			entity.anchorRise = foot(rng);
			entity.isTallOccluder = (index % 2) == 0;
			byChunk.try_emplace(point.chunk(), assets::AsyncChunkPlacementResult{.coord = point.chunk()}).first->second.add(entity);
		}
		for (auto& [chunk, result] : byChunk) {
			scene.executor.storeChunkResult(std::move(result));
			scene.viewChunks.push_back(chunk);
		}
		scene.actors.resize(kActors);
		for (assets::EntitySprite& actor : scene.actors) {
			actor.position = {(unit(rng) - 0.5F) * kWidth, (unit(rng) - 0.5F) * kHeight};
			actor.anchorY = actor.position.y + 0.9F;
		}
		scene.camera.setCenter(middle());
	}

} // namespace

static void BM_WorldDepthGather_SteadyView(benchmark::State& state) {
	Scene scene;
	fill(scene, static_cast<int>(state.range(0)));
	const assets::DrawBound			   everywhere = assets::DrawBound::everywhere();
	const assets::RenderFrame ctxFrame(scene.camera, 1920, 1080, 16.0F);
	const glm::vec2				   landing = ctxFrame.meters(middle()); // the actors are measured from there
	const assets::DrawBound ctxBound = everywhere.shifted(landing.x, landing.y);
	const assets::RenderContext		   ctx{scene.executor, scene.viewChunks, &scene.actors, ctxFrame, ctxBound, landing};
	assets::WorldDepthGather		   gather;
	std::vector<assets::DepthSortItem> items;
	gather.gather(ctx, {}, items); // builds each chunk's sorted statics once, as the first frame over a view does

	for (auto _ : state) {
		gather.gather(ctx, {}, items);
		benchmark::DoNotOptimize(items.data());
		benchmark::ClobberMemory();
	}
	state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_WorldDepthGather_SteadyView)->Arg(kMinEntities)->Arg(kMidEntities)->Arg(kMaxEntities);
