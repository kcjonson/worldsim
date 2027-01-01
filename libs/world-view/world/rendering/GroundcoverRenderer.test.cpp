// The groundcover renderer follows the log of removed plants: after any mix of removals it draws what one built afresh
// from the index would, whether it could read them on a frame that drew the chunk or not. What it hands cedar is read back
// from the null backend.

#include "world/rendering/GroundcoverRenderer.h"
#include "world/rendering/RenderStats.h"

#include "BaseShader.h"
#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.test.h>
#include <assets/placement/DrawBound.h>
#include <assets/placement/EntitySprite.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/RenderContext.h>
#include <assets/placement/RenderFrame.h>
#include <assets/placement/SpatialIndex.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/InstanceData.h>
#include <cedar/primitives/Primitives.h>
#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

	using cedar::backend::NullBackend;

	constexpr int	kWidth = 800;
	constexpr int	kHeight = 600;
	constexpr float kGrassZoom = 3.0F;
	constexpr float kTooFarForGrassZoom = 0.5F;

	/// A tuft as drawn: its place from the chunk's middle, its rotation, and its scale.
	using Drawn = std::tuple<float, float, float, float>;

	class GroundcoverRendererTest : public assets::parts_fixtures::PartsTest {
	  protected:
		void SetUp() override {
			PartsTest::SetUp();
			auto null = std::make_unique<NullBackend>();
			backend = null.get();
			cedar::Primitives::init(std::move(null), base_shader::source());
			cedar::Primitives::setViewport(kWidth, kHeight);
			folder.write("Tuft/tuft.svg", assets::parts_fixtures::svg(0.4F, 0.4F));
			for (const char* defName : {"Tuft", "OtherTuft"}) {
				assets::AssetDefinition tuft;
				tuft.defName = defName;
				tuft.assetType = assets::AssetType::Simple;
				tuft.role = assets::AssetRole::Groundcover;
				tuft.svgPaths = {"tuft.svg"};
				tuft.baseFolder = folder.root / "Tuft";
				tuft.worldHeight = 0.4F;
				tuft.variantCount = 3;
				assets::AssetRegistry::Get().registerTestDefinition(std::move(tuft));
			}
			lookAt(world::test::origin().chunk());
		}

		void TearDown() override {
			cedar::Primitives::shutdown();
			PartsTest::TearDown();
		}

		void lookAt(world::ChunkCoordinate looked) {
			chunk = looked;
			camera.setCenter(world::WorldPoint::fromMiddle(chunk));
			camera.setZoom(kGrassZoom);
		}

		assets::PlacedEntity tuftAt(glm::dvec2 meters, const std::string& defName = "Tuft") {
			assets::PlacedEntity tuft;
			tuft.defName = defName;
			tuft.offset = *assets::ChunkOffset::fromMeters(meters);
			tuft.key = ++keys;
			tuft.rotation = static_cast<float>(keys % 60U) * 0.1F;
			tuft.scale = 1.0F + static_cast<float>(keys % 7U) * 0.1F;
			return tuft;
		}

		/// Tufts all over the chunk, with some at the borders of index cells, two on one spot, and a bush.
		std::vector<assets::PlacedEntity> meadow() {
			std::vector<assets::PlacedEntity> placed{
				tuftAt({64.0, 10.0}),	   tuftAt({63.997999, 10.0}), tuftAt({-64.0, -64.0}), tuftAt({-64.002001, -64.002001}),
				tuftAt({0.0, 0.0}),		   tuftAt({-0.002001, 0.0}),  tuftAt({128.0, -128.0}), tuftAt({127.999999, 63.999999}),
				tuftAt({10.123456, 10.5}), tuftAt({10.123456, 10.5}), tuftAt({20.0, 20.0}, "Bush")
			};
			std::mt19937 random(1887); // its numbers are the standard's, the same everywhere
			const auto	 along = [&random] { return static_cast<double>(random() % 400'000'000U) / 1e6 - 200.0; };
			for (int tuft = 0; tuft < 600; ++tuft) {
				const double east = along();
				const double south = along();
				placed.push_back(tuftAt({east, south}, tuft % 4 == 0 ? "OtherTuft" : "Tuft"));
			}
			return placed;
		}

		void store(const std::vector<assets::PlacedEntity>& placed) {
			assets::AsyncChunkPlacementResult result{};
			result.coord = chunk;
			for (const assets::PlacedEntity& entity : placed) {
				result.add(entity);
			}
			executor.storeChunkResult(std::move(result));
		}

		void remove(const assets::PlacedEntity& entity) {
			ASSERT_TRUE(executor.removeEntity(chunk, entity.point(chunk), entity.defName));
		}

		void render(worldview::GroundcoverRenderer& renderer, std::span<const world::ChunkCoordinate> shown) {
			const assets::RenderFrame frame(camera, kWidth, kHeight, world::kBasePixelsPerMeter);
			const assets::DrawBound	  bound = assets::DrawBound::everywhere();
			worldview::RenderStats	  stats;
			backend->clearRecord();
			renderer.render(
				{.executor = executor, .viewChunks = shown, .dynamicEntities = &noSprites, .frame = frame, .drawBound = bound}, stats
			);
		}

		/// What a frame with the chunk in view draws, in the order drawn.
		std::vector<Drawn> draw(worldview::GroundcoverRenderer& renderer) {
			render(renderer, {&chunk, 1});
			std::vector<Drawn> drawn;
			for (const NullBackend::RecordedDraw& call : backend->draws()) {
				const std::span<const std::uint8_t> bytes = backend->bufferContents(backend->geometry(call.call.geometry)->instances);
				for (std::size_t tuft = 0; tuft < static_cast<std::size_t>(call.call.instanceCount); ++tuft) {
					cedar::InstanceData instance;
					std::memcpy(&instance, bytes.data() + tuft * sizeof(instance), sizeof(instance));
					drawn.emplace_back(instance.worldPosition.x, instance.worldPosition.y, instance.rotation, instance.scale);
				}
			}
			return drawn;
		}

		static std::vector<Drawn> sorted(std::vector<Drawn> drawn) {
			std::sort(drawn.begin(), drawn.end());
			return drawn;
		}

		/// What a renderer that has seen nothing before draws, sorted.
		std::vector<Drawn> drawnAfresh() {
			worldview::GroundcoverRenderer fresh(executor);
			return sorted(draw(fresh));
		}

		NullBackend*							backend = nullptr;
		assets::PlacementExecutor				executor{assets::AssetRegistry::Get()};
		world::ChunkCoordinate					chunk;
		world::WorldCamera						camera;
		const std::vector<assets::EntitySprite> noSprites;
		std::uint64_t							keys = 0;
	};

	class GroundcoverPlacesTest : public GroundcoverRendererTest, public ::testing::WithParamInterface<world::test::TestPlace> {};

	// One tuft, the awkward ones, a third of the meadow, then all of it: what goes is what was removed, and the rest is drawn
	// in the order it was, so no tuft comes over another it was under.
	TEST_P(GroundcoverPlacesTest, RemovedTuftsGoAndTheRestStayAsTheyStood) {
		lookAt(world::test::pointAt(GetParam()).chunk());
		std::vector<assets::PlacedEntity> left = meadow();
		store(left);
		worldview::GroundcoverRenderer renderer(executor);
		std::vector<Drawn>			   expected = draw(renderer);
		ASSERT_EQ(expected.size(), left.size() - 1) << "all but the bush";

		const auto removeWhere = [&](const auto& goes) {
			std::vector<assets::PlacedEntity> kept;
			for (std::size_t index = 0; index < left.size(); ++index) {
				if (!goes(index)) {
					kept.push_back(left[index]);
					continue;
				}
				remove(left[index]);
				const glm::vec2 place(left[index].offset.meters());
				const auto		gone = std::find_if(expected.begin(), expected.end(), [&](const Drawn& drawn) {
					 return std::get<0>(drawn) == place.x && std::get<1>(drawn) == place.y;
				 });
				if (left[index].defName != "Bush") {
					ASSERT_NE(gone, expected.end());
					expected.erase(gone);
				}
			}
			left = std::move(kept);
			EXPECT_EQ(draw(renderer), expected);
			EXPECT_EQ(executor.removalsHeld(), 0U);
			EXPECT_EQ(sorted(expected), drawnAfresh());
		};
		removeWhere([](std::size_t index) { return index == 300; });
		removeWhere([](std::size_t index) { return index < 11 && index != 9; }); // one of the two on one spot stays
		removeWhere([](std::size_t index) { return index % 3 == 0; });
		removeWhere([](std::size_t) { return true; });
		EXPECT_TRUE(expected.empty());
	}

	INSTANTIATE_TEST_SUITE_P(
		Everywhere,
		GroundcoverPlacesTest,
		::testing::ValuesIn(world::test::kTestPlaces),
		[](const ::testing::TestParamInfo<world::test::TestPlace>& place) { return std::string(place.param.name); }
	);

	// Frames that draw no grass still read the log, so it empties, and the tufts are gone when the grass is drawn again.
	TEST_F(GroundcoverRendererTest, RemovalsAreReadWhileNoGrassIsDrawn) {
		const std::vector<assets::PlacedEntity> placed = meadow();
		store(placed);
		worldview::GroundcoverRenderer renderer(executor);
		const std::size_t			   whole = draw(renderer).size();

		remove(placed[100]);
		camera.setZoom(kTooFarForGrassZoom);
		EXPECT_TRUE(draw(renderer).empty());
		EXPECT_EQ(executor.removalsHeld(), 0U) << "zoomed out";

		remove(placed[200]);
		camera.setZoom(kGrassZoom);
		render(renderer, {});
		EXPECT_TRUE(backend->draws().empty());
		EXPECT_EQ(executor.removalsHeld(), 0U) << "the chunk out of view";

		const std::vector<Drawn> drawn = draw(renderer);
		EXPECT_EQ(drawn.size(), whole - 2);
		EXPECT_EQ(sorted(drawn), drawnAfresh());
	}

	// Removals in a chunk never drawn, and in one that unloads, or unloads and is placed again, before a frame reads them.
	TEST_F(GroundcoverRendererTest, AChunkThatComesAndGoesIsBuiltFromItsIndex) {
		std::vector<assets::PlacedEntity> placed = meadow();
		store(placed);
		worldview::GroundcoverRenderer renderer(executor);
		const auto					   removeLast = [&] {
			remove(placed.back());
			placed.pop_back();
		};
		removeLast();
		EXPECT_EQ(sorted(draw(renderer)), drawnAfresh()) << "removed before the chunk was first drawn";

		removeLast();
		executor.unloadChunk(chunk);
		renderer.forgetChunk(chunk);
		EXPECT_TRUE(draw(renderer).empty()) << "unloaded";
		EXPECT_EQ(executor.removalsHeld(), 0U);

		store(placed);
		const std::size_t whole = draw(renderer).size();
		removeLast();
		executor.unloadChunk(chunk);
		renderer.forgetChunk(chunk);
		store(placed);
		removeLast();
		const std::vector<Drawn> drawn = draw(renderer);
		EXPECT_EQ(drawn.size(), whole - 2) << "one before the reload and one after";
		EXPECT_EQ(sorted(drawn), drawnAfresh());
		EXPECT_EQ(executor.removalsHeld(), 0U);
	}

	// The log can name one tuft twice, where its chunk was stored with it again in between: the second finds it gone, and takes
	// no other.
	TEST_F(GroundcoverRendererTest, ATuftNamedTwiceGoesOnce) {
		const std::vector<assets::PlacedEntity> placed = meadow();
		store(placed);
		worldview::GroundcoverRenderer renderer(executor);
		const std::size_t			   whole = draw(renderer).size();
		remove(placed[100]);
		store(placed);
		remove(placed[100]);
		EXPECT_EQ(executor.removalsHeld(), 2U);
		const std::vector<Drawn> drawn = draw(renderer);
		EXPECT_EQ(drawn.size(), whole - 1);
		EXPECT_EQ(sorted(drawn), drawnAfresh());
	}

#ifdef DEVELOPMENT_BUILD
	// A chunk of dense grassland holds 150,000 tufts, so building its lists must not look a name up for each.
	TEST_F(GroundcoverRendererTest, BuildingAChunkLooksNoNameUpPerTuft) {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const auto			   lookupsWith = [&](int tufts) {
			std::vector<assets::PlacedEntity> placed;
			for (int tuft = 0; tuft < tufts; ++tuft) {
				placed.push_back(tuftAt({static_cast<double>(tuft), 0.0}));
			}
			store(placed);
			worldview::GroundcoverRenderer renderer(executor);
			const std::uint64_t			   before = registry.nameLookups();
			EXPECT_EQ(draw(renderer).size(), placed.size());
			return registry.nameLookups() - before;
		};
		(void)lookupsWith(1); // makes the meshes
		registry.countNameLookups(true);
		const std::uint64_t one = lookupsWith(1);
		const std::uint64_t hundred = lookupsWith(100);
		registry.countNameLookups(false);
		EXPECT_GT(one, 0U);
		EXPECT_EQ(hundred, one);
	}
#endif

} // namespace
