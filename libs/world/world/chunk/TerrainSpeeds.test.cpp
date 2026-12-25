#include "world/chunk/TerrainSpeeds.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include "world/chunk/ChunkManager.h"
#include "world/chunk/SyntheticWorldSampler.h"
#include "world/chunk/TerrainPolygonQuery.h"
#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldGrid.h"

#include <core/Vec2i64.h>
#include <gtest/gtest.h>

#include <memory>
#include <optional>

namespace world {

	namespace {
		constexpr float kWading = 0.5F;

		// Every land surface walks at its own pace; Water's entry is one no point may read.
		SurfaceSpeedModifiers distinctModifiers() {
			SurfaceSpeedModifiers modifiers;
			for (std::size_t id = 0; id < kSurfaceCount; ++id) {
				modifiers[id] = 0.6F + 0.05F * static_cast<float>(id);
			}
			modifiers[static_cast<std::size_t>(Surface::Water)] = 9.0F;
			return modifiers;
		}
	} // namespace

	// The waterline decides wading, never the tile: the pond's bank tiles and its rings disagree in places,
	// and each side of a ring walks as the ring says. Speeds read the ground alone: the chunk is never placed.
	TEST(TerrainSpeedsTest, TheWaterlineDecidesWadingAndTheDrawnSurfaceTheRest) {
		const WorldGrid::Scope				grid{test::earthSheet()};
		const worldgen::PondNetwork2D::Pond pond{.cx = 200.0, .cy = 200.0, .radius = 15.0F, .phaseA = 0.0F, .phaseB = 0.0F, .depth = 120};
		ChunkManager						chunks(std::make_unique<SyntheticWorldSampler>(7U, SyntheticMap{.pond = pond}));
		chunks.setLoadRadius(0);
		chunks.update(world::test::origin() + glm::vec2(200.0F, 200.0F));
		chunks.finishPendingGeneration();
		const Chunk* chunk = chunks.getChunk({Sheet::Main, 0, 0});
		ASSERT_NE(chunk, nullptr);
		ASSERT_FALSE(chunks.placed({Sheet::Main, 0, 0})) << "ground ready, entities not handed over";

		const SurfaceSpeedModifiers modifiers = distinctModifiers();
		const TerrainSpeeds			terrain(chunks, modifiers, kWading);
		const TerrainPolygonQuery	water(chunk->terrainPolygons());

		std::optional<cedar::Vec2> landOnWaterTile;
		std::optional<cedar::Vec2> waterOnLandTile;
		for (float y = 175.125F; y < 225.0F; y += 0.25F) {
			for (float x = 175.125F; x < 225.0F; x += 0.25F) {
				const cedar::Vec2 point{x, y};
				const bool		  tileIsWater =
					chunk->getTile(static_cast<uint16_t>(x), static_cast<uint16_t>(y)).surface == Surface::Water;
				const WorldPoint at = test::origin() + glm::vec2(x, y);
				const bool		 inside = water.isInsideWater(Frame::atCorner(chunk->coordinate()).millimeters(at));
				const float		 pace = terrain.speedModifierAt(at);
				if (inside) {
					ASSERT_EQ(pace, kWading) << x << ", " << y;
				} else {
					const Surface drawn = drawnSurfaceAt(*chunk, at);
					ASSERT_NE(drawn, Surface::Water) << x << ", " << y;
					ASSERT_EQ(pace, modifiers[static_cast<std::size_t>(drawn)]) << x << ", " << y;
				}
				if (tileIsWater && !inside && !landOnWaterTile) {
					landOnWaterTile = point;
				}
				if (!tileIsWater && inside && !waterOnLandTile) {
					waterOnLandTile = point;
				}
			}
		}
		EXPECT_TRUE(landOnWaterTile.has_value()) << "a point on the land side of the waterline on a Water tile";
		EXPECT_TRUE(waterOnLandTile.has_value()) << "a point inside the waterline on a land tile";
		EXPECT_EQ(terrain.speedModifierAt(test::origin() + glm::vec2(200.0F, 200.0F)), kWading) << "the pond's middle";
	}

	// Nowhere a chunk is ready, the ground is no slower than a floor of modifier 1.
	TEST(TerrainSpeedsTest, WithNoReadyChunkThePaceIsOne) {
		const WorldGrid::Scope grid{test::earthSheet()};
		ChunkManager		chunks(std::make_unique<SyntheticWorldSampler>(7U, SyntheticMap{}));
		const TerrainSpeeds terrain(chunks, distinctModifiers(), kWading);
		EXPECT_EQ(terrain.speedModifierAt(test::origin() + glm::vec2(10.0F, 10.0F)), 1.0F);
	}

} // namespace world
