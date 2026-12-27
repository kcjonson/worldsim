// What a frame pays for groundcover in one chunk of dense grassland, out of view so that nothing is drawn or uploaded:
// with the tufts of one half metre of a strip a metre wide just removed, and with the chunk's lists to build.

#include "world/rendering/GroundcoverRenderer.h"
#include "world/rendering/RenderStats.h"

#include "BaseShader.h"
#include <assets/AssetChecks.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/DrawBound.h>
#include <assets/placement/EntitySprite.h>
#include <assets/placement/PlacedGround.test.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/RenderContext.h>
#include <assets/placement/RenderFrame.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>
#include <test-support/RepoRoot.h>
#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <worldgen/data/Biome.h>

#include <benchmark/benchmark.h>
#include <glm/vec2.hpp>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

	constexpr std::uint64_t kSeed = 424242;
	constexpr std::int64_t	kHalfMetersBared = 500;
	constexpr std::int64_t	kBuilds = 10;
	constexpr int			kWidth = 1920;
	constexpr int			kHeight = 1080;

	struct Tuft {
		world::WorldPoint point;
		std::string		  defName;
	};

	/// A grassland chunk placed with the shipped groundcover, and a camera close enough to draw grass, 2 km east of it.
	class Grassland {
	  public:
		Grassland() {
			cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
			cedar::Primitives::setViewport(kWidth, kHeight);
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.loadDefinitionsFromFolder(
				(test_support::repoRoot() / "assets" / "world" / "groundcover").string(), assets::AssetChecks::Game
			);
			executor = std::make_unique<assets::PlacementExecutor>(registry);
			executor->initialize();
			executor->storeChunkResult(executor->computeChunkEntities(assets::testing::contextOn(
				assets::testing::dryPlanet(worldgen::Biome::TemperateGrassland), *executor, chunks.front(), kSeed
			)));
			camera.setZoom(10.0F);
			camera.setCenter(world::WorldPoint::fromMiddle(chunks.front()) + glm::dvec2(2000.0, 0.0));
		}

		~Grassland() {
			executor.reset();
			assets::AssetRegistry::Get().clear();
			cedar::Primitives::shutdown();
		}

		Grassland(const Grassland&) = delete;
		Grassland& operator=(const Grassland&) = delete;

		[[nodiscard]] world::ChunkCoordinate chunk() const { return chunks.front(); }
		[[nodiscard]] std::size_t			 tuftCount() const { return executor->getChunkIndex(chunk())->size(); }

		/// The tufts of `count` pieces of ground a metre by half a metre, each with some, spread evenly over the chunk.
		[[nodiscard]] std::vector<std::vector<Tuft>> halfMeters(std::size_t count) const {
			std::map<std::pair<int, int>, std::vector<Tuft>> pieces;
			executor->getChunkIndex(chunk())->forEach([&](const assets::PlacedEntity& entity) {
				const glm::dvec2 meters = entity.offset.meters();
				pieces[{static_cast<int>(std::floor(meters.x)), static_cast<int>(std::floor(meters.y * 2.0))}].push_back(
					{entity.point(chunk()), entity.defName}
				);
			});
			std::vector<std::vector<Tuft>> spread;
			const std::size_t			   step = pieces.size() / count;
			std::size_t					   piece = 0;
			for (auto& [corner, tufts] : pieces) {
				if (step > 0 && piece++ % step == 0 && spread.size() < count) {
					spread.push_back(std::move(tufts));
				}
			}
			return spread;
		}

		/// The seconds one frame's groundcover takes.
		[[nodiscard]] double secondsToRender(worldview::GroundcoverRenderer& renderer) const {
			const assets::RenderFrame	frame(camera, kWidth, kHeight, world::kBasePixelsPerMeter);
			const assets::RenderContext context{
				.executor = *executor, .viewChunks = chunks, .dynamicEntities = &noSprites, .frame = frame, .drawBound = everywhere
			};
			worldview::RenderStats stats;
			const auto			   start = std::chrono::steady_clock::now();
			renderer.render(context, stats);
			return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		}

		std::unique_ptr<assets::PlacementExecutor> executor;

	  private:
		const std::vector<world::ChunkCoordinate> chunks{world::test::origin().chunk()};
		const std::vector<assets::EntitySprite>	  noSprites;
		const assets::DrawBound					  everywhere = assets::DrawBound::everywhere();
		world::WorldCamera						  camera;
	};

	void halfAMeterBared(benchmark::State& state) {
		const Grassland						 grassland;
		const std::vector<std::vector<Tuft>> pieces = grassland.halfMeters(static_cast<std::size_t>(kHalfMetersBared));
		if (pieces.size() < static_cast<std::size_t>(kHalfMetersBared)) {
			state.SkipWithError("too little grass grew");
			return;
		}
		const std::size_t			   tufts = grassland.tuftCount();
		worldview::GroundcoverRenderer renderer(*grassland.executor);
		benchmark::DoNotOptimize(grassland.secondsToRender(renderer)); // builds the chunk's lists

		std::size_t next = 0;
		std::size_t bared = 0;
		for (auto _ : state) {
			for (const Tuft& tuft : pieces[next]) {
				bared += grassland.executor->removeEntity(grassland.chunk(), tuft.point, tuft.defName) ? 1 : 0;
			}
			++next;
			state.SetIterationTime(grassland.secondsToRender(renderer));
		}
		state.counters["tuftsInChunk"] = static_cast<double>(tufts);
		state.counters["tuftsBared"] = benchmark::Counter(static_cast<double>(bared), benchmark::Counter::kAvgIterations);
	}
	BENCHMARK(halfAMeterBared)->Iterations(kHalfMetersBared)->UseManualTime()->Unit(benchmark::kMicrosecond);

	void aChunksListsBuilt(benchmark::State& state) {
		const Grassland				   grassland;
		worldview::GroundcoverRenderer renderer(*grassland.executor);
		for (auto _ : state) {
			renderer.forgetChunk(grassland.chunk());
			state.SetIterationTime(grassland.secondsToRender(renderer));
		}
		state.counters["tuftsInChunk"] = static_cast<double>(grassland.tuftCount());
	}
	BENCHMARK(aChunksListsBuilt)->Iterations(kBuilds)->UseManualTime()->Unit(benchmark::kMillisecond);

} // namespace
