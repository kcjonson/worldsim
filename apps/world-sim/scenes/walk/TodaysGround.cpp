#include "TodaysGround.h"

#include "WalkCamera.h"

#include <assets/placement/DrawBound.h>
#include <assets/placement/RenderFrame.h>
#include <world/BiomeWeights.h>
#include <world/chunk/ChunkSampleResult.h>
#include <world/chunk/RiverTestWorld.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace world_sim::walk {

	namespace {

		const world::ChunkCoordinate kMiddle{world::Sheet::Main, 3, -2};

		// One biome and another either side of a line through the middle of a chunk.
		class TwoBiomes final : public world::IWorldSampler {
		  public:
			TwoBiomes(worldgen::Biome one, worldgen::Biome other)
				: IWorldSampler(world::WorldGrid::active()),
				  one(one),
				  other(other) {}

			[[nodiscard]] world::ChunkSampleResult sampleChunk(world::ChunkCoordinate chunk) const override {
				const auto weights = [this](const world::ChunkPlace& place) {
					constexpr double kAngle = 0.6;
					constexpr double kHalfMeters = 500.0;
					const glm::dvec2 gap = world::sheetMeters(place) -
										   (glm::dvec2(kMiddle.column(), kMiddle.row()) + 0.5) * static_cast<double>(world::kChunkSize);
					const double		past = (gap.x * std::cos(kAngle) + gap.y * std::sin(kAngle)) / kHalfMeters;
					const auto			share = static_cast<float>(0.5 + 0.5 * std::clamp(past, -1.0, 1.0));
					world::BiomeWeights out;
					out.set(one, 1.0F);
					if (one != other) {
						out.set(one, 1.0F - share);
						out.set(other, share);
						out.normalize();
					}
					return out;
				};
				const auto elevation = [&](const world::ChunkPlace& place) {
					const world::BiomeWeights here = weights(place);
					return 10.0F * (1.0F - here.get(worldgen::Biome::Lake) - here.get(worldgen::Biome::Ocean));
				};
				world::ChunkSampleResult sample;
				const auto				 corners = world::chunkCornerPlaces(chunk);
				for (std::size_t i = 0; i < corners.size(); ++i) {
					sample.cornerBiomes[i] = weights(corners[i]);
					sample.cornerElevations[i] = elevation(corners[i]);
				}
				world::fillNeighborhoodCorners(sample, chunk, weights, elevation);
				return sample;
			}
			[[nodiscard]] std::uint64_t getWorldSeed() const override { return 424242; }

		  private:
			worldgen::Biome one;
			worldgen::Biome other;
		};

	} // namespace

	TodaysGround::TodaysGround(const worldview::GroundTileBank& tiles, const world::grove::CanopyCover& canopy, const Args& args)
		: sheet(world::test::earthSheet()) {
		world::WorldPoint					  middle(kMiddle, glm::dvec2(world::kChunkSize / 2.0));
		std::unique_ptr<world::IWorldSampler> sampler;
		if (args.hasRiver) {
			const world::river_test::CarvedRiverWorld river = world::river_test::makeCarvedRiverWorld();
			std::ranges::fill(river.world->data.biome, static_cast<std::uint8_t>(args.one));
			middle = river.source;
			sampler = std::make_unique<world::GeneratedWorldSampler>(river.world, world::WorldGrid::active());
		} else {
			sampler = std::make_unique<TwoBiomes>(args.one, args.other);
		}
		chunks = std::make_unique<world::ChunkManager>(std::move(sampler), canopy);
		chunks->setLoadRadius(1);
		chunks->setUnloadRadius(2);
		renderer = std::make_unique<worldview::ChunkRenderer>(tiles, *chunks);
		camera.setCenter(middle);
	}

	TodaysGround::~TodaysGround() = default;

	void TodaysGround::moveBy(const glm::dvec2& onScreenMeters) {
		camera.setCenter(camera.center() + onScreenMeters);
	}

	bool TodaysGround::prepare(const glm::ivec2& viewport, float zoom) {
		camera.setZoom(zoom);
		constexpr auto kScale = static_cast<float>(WalkCamera::kPixelsPerMeter);
		chunks->update(camera.center(), camera.visibleGround(viewport.x, viewport.y, kScale).boxFrom(camera.center()).centredSize());
		chunks->finishPendingGeneration();
		return !chunks->viewsBuilding();
	}

	void TodaysGround::draw(const glm::ivec2& viewport, float zoom) {
		camera.setZoom(zoom);
		constexpr auto kScale = static_cast<float>(WalkCamera::kPixelsPerMeter);
		renderer->render(*chunks, assets::DrawBound::everywhere(), assets::RenderFrame(camera, viewport.x, viewport.y, kScale));
	}

	std::size_t TodaysGround::bytesInView() const {
		return renderer->cachedTileBytes() + renderer->cachedWaterBytes();
	}

} // namespace world_sim::walk
