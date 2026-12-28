#include "DynamicEntityRenderSystem.h"
#include "DrawnFrame.test.h"
#include "TurnedView.test.h"

#include <ecs/ChunkHolding.h>
#include <ecs/EntityPosition.h>
#include <ecs/PlaceRounding.test.h>
#include <assets/ItemView.h>
#include <assets/PartsAsset.test.h>
#include <ecs/World.h>
#include <assets/AssetRegistry.test.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Movement.h>
#include <ecs/components/Appearance.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <numbers>
#include <ecs/TestPlanetClock.test.h>

#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/RenderContext.h>
#include <assets/placement/WorldDepthSort.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <memory>
#include <span>

#include "BaseShader.h"
#include "world/rendering/EntityRenderer.h"
#include "world/rendering/SelectionOutline.h"
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/MadeUpGround.h>

namespace {

	// Places in these tests are metres from the middle of a chunk, and so are the records of a view over it.
	const world::WorldPoint kLanding = world::test::origin();

	constexpr const char* kMoverDefName = "Test_RenderedMover";

	class MoverRenderTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			worldview::test::lookAt(render, kLanding);
			colonist = addEntity({0.0F, 0.0F}, "Test_RenderedColonist");
			world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Tester"});
			ecs::joinColony(world, colonist);
			ecs::Memory memory;
			memory.sightRadius = 15.0F;
			world.addComponent<ecs::Memory>(colonist, std::move(memory));
			world.addComponent<ecs::AgentRadius>(colonist, ecs::AgentRadius{});
			for (int tick = 0; tick < 12; ++tick) {
				world.update(0.016F);
			}
		}

		ecs::EntityID addEntity(glm::vec2 at, const char* defName) {
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, kLanding + at);
			world.addComponent<ecs::Rotation>(entity, ecs::Rotation{0.0F});
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			return entity;
		}

		// A thing that moves by itself and is not a colonist.
		ecs::EntityID addMover(glm::vec2 at) {
			const ecs::EntityID mover = addEntity(at, kMoverDefName);
			world.addComponent<ecs::AgentRadius>(mover, ecs::AgentRadius{});
			return mover;
		}

		[[nodiscard]] std::size_t drawn(const char* defName) {
			worldview::test::drawFrame(world, movers, render, 0.016F);
			const auto& data = render.getRenderData();
			return static_cast<std::size_t>(std::count_if(data.begin(), data.end(), [defName](const assets::EntitySprite& placed) {
				return placed.defName == defName;
			}));
		}

		ecs::World								world;
		ecs::VisionSystem&						vision = world.registerSystem<ecs::VisionSystem>();
		ecs::PlayerVisibilitySystem&			visibility = world.registerSystem<ecs::PlayerVisibilitySystem>();
		worldview::DynamicEntityRenderSystem render;
		worldview::DrawnMovers movers;
		ecs::EntityID							colonist = ecs::kInvalidEntity;
	};

} // namespace

TEST_F(MoverRenderTest, MoverOutOfEveryColonistsSightIsAbsentFromTheRenderData) {
	addMover({100.0F, 0.0F});
	ASSERT_FALSE(visibility.isVisible(kLanding + glm::vec2{100.0F, 0.0F}));
	EXPECT_EQ(drawn(kMoverDefName), 0U);
}

TEST_F(MoverRenderTest, MoverInsideAColonistsSightIsPresent) {
	addMover({5.0F, 0.0F});
	ASSERT_TRUE(visibility.isVisible(kLanding + glm::vec2{5.0F, 0.0F}));
	EXPECT_EQ(drawn(kMoverDefName), 1U);
}

TEST_F(MoverRenderTest, ColonistsAndThingsThatDoNotMoveDrawWhereThePlayerCannotSee) {
	addEntity({100.0F, 0.0F}, "Test_RenderedStill");
	ASSERT_FALSE(visibility.isVisible(kLanding + glm::vec2{100.0F, 0.0F}));
	EXPECT_EQ(drawn("Test_RenderedStill"), 1U);
	EXPECT_EQ(drawn("Test_RenderedColonist"), 1U);
}

// A thing that does not move is made into a record only within 512 m of the ground the camera shows; a creature is
// made wherever it stands, as are the colonists.
TEST_F(MoverRenderTest, AStillThingFarOutsideTheViewMakesNoRecord) {
	render.setVisibleGround({-20.0F, -20.0F}, {20.0F, 20.0F});
	addEntity({20.0F + 512.0F - 1.0F, 0.0F}, "Test_RenderedNear");
	addEntity({20.0F + 512.0F + 1.0F, 0.0F}, "Test_RenderedFar");
	addEntity({-14600.0F, 107880.0F}, "Test_RenderedFar");
	visibility.setRevealed(true);
	addMover({-14600.0F, 107880.0F});
	EXPECT_EQ(drawn("Test_RenderedNear"), 1U);
	EXPECT_EQ(drawn("Test_RenderedFar"), 0U);
	EXPECT_EQ(drawn(kMoverDefName), 1U);
	EXPECT_EQ(drawn("Test_RenderedColonist"), 1U);
}

TEST_F(MoverRenderTest, RevealDrawsEveryMover) {
	addMover({100.0F, 0.0F});
	visibility.setRevealed(true);
	EXPECT_EQ(drawn(kMoverDefName), 1U);
}

// ─── Parts items in the sorted stream (rotatable-placed-items 8) ─────────────────────────────────────────

namespace {

	using namespace assets::parts_fixtures;

	class ItemStripRecordTest : public PartsTest {
	  protected:
		// A plain 3 m x 1 m bench, 0.8 m tall.
		void SetUp() override {
			PartsTest::SetUp();
			worldview::test::lookAt(render, kLanding);
			writeDef("Bench", "<parts>" + block("bench", -1.5F, -0.5F, 1.5F, 0.5F, 0.0F, 0.8F) + "</parts><placements>" + place("bench") + "</placements>");
			ASSERT_NE(load("Bench"), nullptr);
		}

		ecs::EntityID add(const char* defName, glm::vec2 at, float radians) {
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, kLanding + at);
			world.addComponent<ecs::Rotation>(entity, ecs::Rotation{radians});
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			return entity;
		}

		// 108 km toward the equator, on the landing's meridian: its north is the view's.
		static glm::vec2 farOff() { return {0.0F, world::test::testPlace().latitude < 0.0 ? -107880.0F : 107880.0F}; }

		const std::vector<assets::EntitySprite>& records() {
			worldview::test::drawFrame(world, movers, render, 0.016F);
			return render.getRenderData();
		}

		ecs::World							  world;
		ecs::TimeSystem&					  time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem render;
		worldview::DrawnMovers movers;
	};

} // namespace

TEST_F(ItemStripRecordTest, APartsItemIsOneRecordAStripAnchoredByItsLayout) {
	const glm::vec2 at{0.0F, 20.0F}; // straight south of the view's middle, where its north is the view's
	add("Bench", at, std::numbers::pi_v<float> / 4.0F);
	const std::vector<assets::EntitySprite>& data = records();
	assets::AssetRegistry&					 registry = assets::AssetRegistry::Get();
	const assets::ItemLayout* layout = registry.stripLayout(registry.templateId("Bench", {}), assets::turnQuantaFromDegrees(45.0));
	ASSERT_NE(layout, nullptr);
	ASSERT_EQ(layout->layout.strips.size(), 31U);
	ASSERT_EQ(data.size(), layout->layout.strips.size());
	for (uint32_t i = 0; i < data.size(); ++i) {
		const assets::EntitySprite& record = data[i];
		EXPECT_EQ(record.itemLayout, layout);
		EXPECT_EQ(record.strip, i) << "in the layout's stored order";
		EXPECT_LT(glm::distance(record.position, at), ecs::test::kPlaceRoundingMeters);
		EXPECT_NEAR(record.rotation, 0.0F, 1e-5F) << "the turn is in the view";
		EXPECT_EQ(record.scale, 1.0F);
		EXPECT_FLOAT_EQ(record.anchorY, record.position.y + layout->layout.strips[i].anchorLocalY);
		if (i > 0) {
			EXPECT_GE(record.anchorY, data[i - 1].anchorY) << "ascending, so the stable sort keeps them in order";
		}
	}
}

TEST_F(ItemStripRecordTest, TheTurnComesFromTheEntitysRotation) {
	add("Bench", {0.0F, 0.0F}, -std::numbers::pi_v<float> / 2.0F);
	const std::vector<assets::EntitySprite>& data = records();
	ASSERT_FALSE(data.empty());
	EXPECT_EQ(data.front().itemLayout->turnQuanta, 27000U) << "a quarter turn back is 270 degrees";
}

#ifdef DEVELOPMENT_BUILD
// Telling a parts item apart takes no name lookup: an entity that isn't one costs the lookups it always did, its
// template id (templateId) and its anchor (getDefinition), and a parts item costs its template id alone, however many
// strips it has.
TEST_F(ItemStripRecordTest, TellingAPartsItemApartTakesNoNameLookup) {
	folder.write("Stone/stone.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\"><rect x=\"0\" y=\"0\" width=\"10\" height=\"10\" fill=\"#808080\"/></svg>");
	folder.write(
		"Stone/Stone.xml", "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Stone</defName><assetType>simple</assetType>"
						   "<svgPath>stone.svg</svgPath><worldHeight>0.5</worldHeight></AssetDef></AssetDefinitions>"
	);
	ASSERT_NE(load("Stone"), nullptr);
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	struct Counting {
		assets::AssetRegistry& registry;
		explicit Counting(assets::AssetRegistry& counted) : registry(counted) { registry.countNameLookups(true); }
		~Counting() { registry.countNameLookups(false); }
		Counting(const Counting&) = delete;
		Counting& operator=(const Counting&) = delete;
	} counting{registry};
	const auto lookupsOfAFrame = [&]() {
		const uint64_t before = registry.nameLookups();
		(void)records();
		return registry.nameLookups() - before;
	};

	(void)registry.templateId("Stone", {});
	uint64_t before = registry.nameLookups();
	(void)registry.templateId("Stone", {});
	(void)registry.getDefinition("Stone");
	const uint64_t mainPerEntity = registry.nameLookups() - before;
	before = registry.nameLookups();
	(void)registry.templateId("Bench", {});
	const uint64_t templateIdAlone = registry.nameLookups() - before;

	add("Stone", {0.0F, 0.0F}, 0.0F);
	const uint64_t oneStone = lookupsOfAFrame();
	add("Stone", {5.0F, 0.0F}, 0.0F);
	EXPECT_EQ(lookupsOfAFrame() - oneStone, mainPerEntity) << "a stone looks names up as it did before parts items";

	const uint64_t stones = lookupsOfAFrame();
	add("Bench", {20.0F, 0.0F}, std::numbers::pi_v<float> / 4.0F);
	EXPECT_EQ(lookupsOfAFrame() - stones, templateIdAlone) << "31 strips, one template id";
	for (const assets::EntitySprite& record : render.getRenderData()) {
		if (record.itemLayout != nullptr) {
			EXPECT_TRUE(record.defName.empty()) << "a strip carries its template id and layout, not a name";
		}
	}
}
#endif

// A layout is kept while an item stands at its template and turn: an item turned or removed leaves its old layout
// behind, released at the second update after (the first still has last frame's ask). A reload clears every layout;
// the next update's records point at the new ones, made under the new generation.
TEST_F(ItemStripRecordTest, LayoutsFollowTheItemsAndAReload) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	const ecs::EntityID	   entity = add("Bench", {0.0F, 0.0F}, std::numbers::pi_v<float> / 4.0F);
	const uint32_t		   bench = registry.templateId("Bench", {});
	(void)records();
	EXPECT_TRUE(registry.keepsStripLayout(bench, 4500U));
	world.getComponent<ecs::Rotation>(entity)->radians = std::numbers::pi_v<float> / 2.0F;
	(void)records();
	EXPECT_TRUE(registry.keepsStripLayout(bench, 9000U));
	EXPECT_TRUE(registry.keepsStripLayout(bench, 4500U)) << "asked for last frame";
	(void)records();
	EXPECT_FALSE(registry.keepsStripLayout(bench, 4500U)) << "nothing stands at 45 degrees any more";
	world.destroyEntity(entity);
	(void)records();
	(void)records();
	EXPECT_FALSE(registry.keepsStripLayout(bench, 9000U)) << "the item is gone";

	add("Bench", {0.0F, 0.0F}, std::numbers::pi_v<float> / 4.0F);
	(void)records();
	const uint64_t generation = registry.generation();
	ASSERT_NE(load("Bench"), nullptr);
	ASSERT_NE(registry.generation(), generation);
	const std::vector<assets::EntitySprite>& data = records();
	ASSERT_FALSE(data.empty());
	const assets::ItemLayout* fresh = registry.stripLayout(registry.templateId("Bench", {}), 4500U);
	for (const assets::EntitySprite& record : data) {
		EXPECT_EQ(record.itemLayout, fresh) << "the next frame's records carry the layouts made after the clear";
	}
}

// A pending install keeps the layout at its target's turn, while its crate waits, while a colonist carries it, and once it
// is installed and he is still shown with it, so its reference view stays resident (rotatable-placed-items 10); the
// layout goes once the target is cleared.
TEST_F(ItemStripRecordTest, APendingInstallKeepsTheLayoutAtItsTarget) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	const uint32_t		   bench = registry.templateId("Bench", {});
	const ecs::EntityID	   crate = add("Bench", {0.0F, 0.0F}, 0.0F);
	world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
	(void)records();
	(void)records();
	EXPECT_FALSE(registry.keepsStripLayout(bench, 4500U)) << "no target yet";

	ecs::Packaged* packaged = world.getComponent<ecs::Packaged>(crate);
	packaged->targetPosition = kLanding + glm::vec2{0.0F, 5.0F};
	packaged->targetRotation = std::numbers::pi_v<float> / 4.0F;
	for (int frame = 0; frame < 3; ++frame) {
		(void)records();
		EXPECT_TRUE(registry.keepsStripLayout(bench, 4500U)) << "waiting, frame " << frame;
	}
	const ecs::EntityID carrier = worldview::test::addCarrier(world, kLanding);
	worldview::test::lift(world, carrier, crate);
	for (int frame = 0; frame < 3; ++frame) {
		EXPECT_TRUE(records().empty()) << "a carried crate draws nothing";
		EXPECT_TRUE(registry.keepsStripLayout(bench, 4500U)) << "carried, frame " << frame;
	}
	const double		carried = movers.latest();
	const ecs::Packaged pending = *packaged;
	world.getComponent<ecs::Inventory>(carrier)->carryingPackagedEntity.reset();
	ecs::install(world, crate, *pending.targetPosition, pending.targetRotation);
	movers.record(world, 1.0);
	movers.showAt(carried);
	for (int frame = 0; frame < 3; ++frame) {
		render.collect(world, movers);
		EXPECT_TRUE(render.getRenderData().empty()) << "installed, and still in his arms in the picture";
		EXPECT_TRUE(registry.keepsStripLayout(bench, 4500U)) << "installed, frame " << frame;
	}
	EXPECT_FALSE(records().empty());

	ecs::package(world, crate, pending);
	packaged = world.getComponent<ecs::Packaged>(crate);
	packaged->targetPosition.reset();
	packaged->targetRotation.reset();
	(void)records();
	(void)records();
	EXPECT_FALSE(registry.keepsStripLayout(bench, 4500U)) << "the target is cleared";
}

// A pending install far outside the view makes no record but keeps its layout asked for, as one in view does.
TEST_F(ItemStripRecordTest, AFarPendingInstallKeepsTheLayoutAtItsTarget) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	const uint32_t		   bench = registry.templateId("Bench", {});
	render.setVisibleGround({-20.0F, -20.0F}, {20.0F, 20.0F});
	const ecs::EntityID crate = add("Bench", farOff(), 0.0F);
	world.addComponent<ecs::Packaged>(crate, ecs::Packaged{.targetPosition = kLanding + farOff() + glm::vec2{0.0F, 5.0F}, .targetRotation = std::numbers::pi_v<float> / 4.0F});
	for (int frame = 0; frame < 3; ++frame) {
		EXPECT_TRUE(records().empty()) << "frame " << frame;
		EXPECT_TRUE(registry.keepsStripLayout(bench, 4500U)) << "frame " << frame;
	}
}

// An installed parts item far outside the view makes no record but keeps its layout asked for, so it draws on the frame
// it comes into view.
TEST_F(ItemStripRecordTest, AFarInstalledItemKeepsItsLayout) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	const uint32_t		   bench = registry.templateId("Bench", {});
	render.setVisibleGround({-20.0F, -20.0F}, {20.0F, 20.0F});
	add("Bench", farOff(), std::numbers::pi_v<float> / 4.0F);
	for (int frame = 0; frame < 3; ++frame) {
		EXPECT_TRUE(records().empty()) << "frame " << frame;
		EXPECT_TRUE(registry.keepsStripLayout(bench, 4500U)) << "frame " << frame;
	}
}

// Everything that isn't a parts def is one record as before: rotation forced to 0, no layout.
TEST_F(ItemStripRecordTest, AnEntityThatIsNotAPartsItemIsUntouched) {
	add("Test_RenderedStill", {3.0F, 4.0F}, 1.0F);
	const std::vector<assets::EntitySprite>& data = records();
	ASSERT_EQ(data.size(), 1U);
	EXPECT_EQ(data.front().itemLayout, nullptr);
	EXPECT_EQ(data.front().strip, 0U);
	EXPECT_EQ(data.front().rotation, 0.0F);
	EXPECT_LT(glm::distance(data.front().position, glm::vec2(3.0F, 4.0F)), ecs::test::kPlaceRoundingMeters);
	EXPECT_EQ(data.front().anchorY, data.front().position.y) << "no template: the anchor is the position";
}

// ─── Walk phase runs on game time ────────────────────────────────────────────────────────────────────────

namespace {

	constexpr const char* kWalkerDefName = "Test_Walker";

	class WalkPhaseTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			folder.write(
				"Test_Walker/walker.svg",
				"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 60 100\">"
				"<g id=\"leg\"><path d=\"M20,60 L40,60 L40,95 L20,95 Z\" fill=\"#403a45\"/></g>"
				"<g id=\"torso\"><path d=\"M15,20 L45,20 L45,60 L15,60 Z\" fill=\"#808080\"/></g></svg>"
			);
			folder.write(
				"Test_Walker/walker.motion.xml",
				"<Motion><clip name=\"walk\" stride=\"0.8\"><drive part=\"leg\" node=\"0\" channel=\"rotation\" fn=\"sine\" amp=\"14\" freq=\"1\" phase=\"0.0\"/></clip></Motion>"
			);
			folder.write(
				"Test_Walker/Test_Walker.xml",
				"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Test_Walker</defName><assetType>simple</assetType>"
				"<svgPath>walker.svg</svgPath><motion>walker.motion.xml</motion><worldHeight>1.0</worldHeight></AssetDef></AssetDefinitions>"
			);
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clearDefinitions();
			registry.loadDefinitionsFromFolder(folder.root.string(), assets::AssetChecks::Authoring);
			ASSERT_NE(registry.getDefinition(kWalkerDefName), nullptr);

			worldview::test::lookAt(render, kLanding);
			walker = world.createEntity();
			ecs::setPosition(world, walker, kLanding + glm::vec2{0.0F, 0.0F});
			world.addComponent<ecs::Rotation>(walker, ecs::Rotation{0.0F});
			world.addComponent<ecs::Appearance>(walker, ecs::Appearance{kWalkerDefName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			world.addComponent<ecs::AgentRadius>(walker, ecs::AgentRadius{});
			world.addComponent<ecs::Velocity>(walker, ecs::Velocity{{1.0F, 0.0F}});
		}

		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		[[nodiscard]] float phase() {
			const worldview::DrawnAnimation* animation = render.animationOf(walker);
			return animation != nullptr ? animation->phase : 0.0F;
		}

		// How far one frame of `seconds` moves the walk phase at the current speed.
		float phaseAdvance(float seconds) {
			const float before = phase();
			worldview::test::drawFrame(world, movers, render, seconds);
			return phase() - before;
		}

		assets::TempAssetFolder				  folder;
		ecs::World							  world;
		ecs::TimeSystem&					  time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem render;
		worldview::DrawnMovers movers;
		ecs::EntityID						  walker = ecs::kInvalidEntity;
	};

} // namespace

TEST_F(WalkPhaseTest, MovingEntityAdvancesItsPhaseWhileTheGameRuns) {
	time.setSpeed(ecs::GameSpeed::Normal);
	EXPECT_GT(phaseAdvance(0.1F), 0.0F);
}

TEST_F(WalkPhaseTest, PausedGameHoldsThePhaseWhateverTheFrameTime) {
	time.setSpeed(ecs::GameSpeed::Normal);
	(void)phaseAdvance(0.1F);
	const float held = phase();
	ASSERT_GT(held, 0.0F);
	time.pause();
	worldview::test::drawFrame(world, movers, render, 1.0F);
	EXPECT_EQ(phase(), held);
}

TEST_F(WalkPhaseTest, FastSpeedAdvancesThePhaseThreeTimesAsFarAsNormal) {
	time.setSpeed(ecs::GameSpeed::Normal);
	const float normal = phaseAdvance(0.1F);
	time.setSpeed(ecs::GameSpeed::Fast);
	const float fast = phaseAdvance(0.1F);
	ASSERT_GT(normal, 0.0F);
	EXPECT_NEAR(fast, 3.0F * normal, 1e-5F);
}

namespace {

	// What one draw handed cedar: its uniforms and counts, and the bytes of the buffers it read.
	struct HandedToCedar {
		cedar::Vec2				 cameraPosition{0.0F, 0.0F};
		cedar::Mat4				 transform{1.0F};
		uint32_t				 indexOffset = 0;
		uint32_t				 indexCount = 0;
		uint32_t				 firstInstance = 0;
		uint32_t				 instanceCount = 0;
		std::vector<uint8_t>	 vertices;
		std::vector<uint8_t>	 instances;
	};

	// The most any number of one buffer is from the same of the other.
	float furthestApart(const std::vector<uint8_t>& one, const std::vector<uint8_t>& other) {
		if (one.size() != other.size()) {
			return std::numeric_limits<float>::infinity();
		}
		float furthest = 0.0F;
		for (std::size_t at = 0; at + sizeof(float) <= one.size(); at += sizeof(float)) {
			if (std::memcmp(&one[at], &other[at], sizeof(float)) == 0) {
				continue;
			}
			float first = 0.0F;
			float second = 0.0F;
			std::memcpy(&first, &one[at], sizeof(float));
			std::memcpy(&second, &other[at], sizeof(float));
			furthest = std::isnan(first - second) ? std::numeric_limits<float>::infinity() : std::max(furthest, std::abs(first - second));
		}
		return furthest;
	}

	class DynamicEntityTranslationTest : public ItemStripRecordTest {
	  protected:
		void SetUp() override {
			ItemStripRecordTest::SetUp();
			auto null = std::make_unique<cedar::backend::NullBackend>();
			backend = null.get();
			cedar::Primitives::init(std::move(null), base_shader::source());
			cedar::Primitives::setViewport(1920, 1080);
		}

		void TearDown() override {
			cedar::Primitives::shutdown();
			ItemStripRecordTest::TearDown();
		}

		cedar::backend::NullBackend* backend = nullptr;
	};

} // namespace

// The same benches, one selected, and camera hand cedar the same draws wherever on the planet they are, measured from a
// chunk next to the camera's so the dynamic origin isn't the anchor; and the outline's keys equal its owner's.
TEST_F(DynamicEntityTranslationTest, TheSameThingsHandCedarTheSameDrawsEverywhere) {
	const std::array<glm::dvec2, 3>			 around{glm::dvec2(2.0, 1.0), glm::dvec2(9.75, -6.5), glm::dvec2(-0.003, 4.004)};
	const auto drawnAt = [&](const world::test::TestPlace& place) {
		const world::WorldPoint				  camera = world::test::origin(world::test::pointAt(place).chunk()) + glm::dvec2(3.5, 3.25);
		ecs::World							  things;
		things.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem render;
		worldview::DrawnMovers				  movers;
		for (const glm::dvec2& offset : around) {
			const ecs::EntityID entity = things.createEntity();
			ecs::setPosition(things, entity, camera + offset);
			things.addComponent<ecs::Rotation>(entity, ecs::Rotation{0.3F});
			things.addComponent<ecs::Appearance>(entity, ecs::Appearance{"Bench", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		}
		world::WorldCamera view;
		view.setCenter(camera);
		view.setZoom(3.0F);
		const world::ChunkCoordinate beside = world::WorldGrid::active().neighbors(view.currentChunk()).front();
		render.setOrigin(beside, view.ground());
		worldview::test::drawFrame(things, movers, render, 0.016F);
		const std::vector<assets::EntitySprite>& records = render.getRenderData();
		EXPECT_FALSE(records.empty());

		const assets::RenderFrame frame(view, 1920, 1080, 16.0F);
		EXPECT_NE(frame.origin(render.renderDataOrigin()), glm::vec2(0.0F, 0.0F)) << "measured from a chunk that isn't the anchor";

		// The first bench selected, its outline built as SelectionSystem builds it: measured from the render data's chunk.
		const assets::EntitySprite& owner = records.front();
		worldview::SelectionOutline outline;
		outline.origin = render.renderDataOrigin();
		outline.itemLayout = owner.itemLayout;
		outline.itemPosition = owner.position;
		outline.pieces.push_back({.lines = {{{owner.position.x - 2.0F, owner.position.y - 1.0F},
											 {owner.position.x + 2.0F, owner.position.y - 1.0F},
											 {owner.position.x + 2.0F, owner.position.y + 1.0F}}},
								  .closed = true,
								  .anchorY = owner.anchorY});
		outline.valid = true;

		// The outline's keys are its owner's in the stream, bit for bit.
		assets::PlacementExecutor						 executor(assets::AssetRegistry::Get());
		const assets::DrawBound							 bound = assets::DrawBound::everywhere();
		const assets::RenderContext						 context{
									 .executor = executor,
									 .viewChunks = {},
									 .dynamicEntities = &records,
									 .frame = frame,
									 .drawBound = bound,
									 .dynamicOrigin = frame.origin(render.renderDataOrigin()),
		 };
		assets::WorldDepthGather		   gather;
		std::vector<assets::DepthSortItem> sorted;
		gather.gather(context, {}, sorted);
		const glm::vec2 outlineOrigin = frame.origin(outline.origin);
		const auto		ownerItem = std::find_if(sorted.begin(), sorted.end(), [&](const assets::DepthSortItem& item) {
			 return item.upright->itemLayout == owner.itemLayout && item.upright->position == owner.position;
		 });
		EXPECT_NE(ownerItem, sorted.end());
		if (ownerItem != sorted.end()) {
			EXPECT_EQ(outline.pieces.front().anchorY + outlineOrigin.y, ownerItem->anchorY);
			EXPECT_EQ(outline.itemPosition + outlineOrigin, ownerItem->position);
		}

		// What the renderer hands cedar.
		world::globe::test_support::MadeUpGround land(world::WorldGrid::active().planet());
		worldview::EntityRenderer				 renderer(land.keeper(), executor);
		renderer.setSelectionOutline(outline);
		backend->clearRecord();
		renderer.render({}, records, render.renderDataOrigin(), bound, frame);
		cedar::Primitives::flush();
		std::vector<HandedToCedar> handed;
		for (const cedar::backend::NullBackend::RecordedDraw& draw : backend->draws()) {
			HandedToCedar one{draw.uniforms.cameraPosition, draw.uniforms.transform, draw.call.indexOffset, draw.call.indexCount,
							  draw.call.firstInstance, draw.call.instanceCount, {}, {}};
			if (const cedar::backend::GeometryDesc* geometry = backend->geometry(draw.call.geometry); geometry != nullptr) {
				const std::span<const uint8_t> vertices = backend->bufferContents(geometry->vertices);
				const std::span<const uint8_t> instances = backend->bufferContents(geometry->instances);
				one.vertices.assign(vertices.begin(), vertices.end());
				one.instances.assign(instances.begin(), instances.end());
			}
			handed.push_back(std::move(one));
		}
		return handed;
	};

	const std::vector<HandedToCedar> near = drawnAt(world::test::kLandingPlace);
	ASSERT_FALSE(near.empty());
	for (const world::test::TestPlace& place : world::test::kTestPlaces) {
		if (std::abs(place.latitude) > 89.9) {
			continue; // so near a pole each bench has a turn of its own
		}
		SCOPED_TRACE(place.name);
		const std::vector<HandedToCedar> there = drawnAt(place);
		ASSERT_EQ(there.size(), near.size());
		for (std::size_t draw = 0; draw < near.size(); ++draw) {
			EXPECT_LT(glm::distance(there[draw].cameraPosition, near[draw].cameraPosition), ecs::test::kPlaceRoundingMeters);
			EXPECT_EQ(there[draw].transform, near[draw].transform);
			EXPECT_EQ(there[draw].indexOffset, near[draw].indexOffset);
			EXPECT_EQ(there[draw].indexCount, near[draw].indexCount);
			EXPECT_EQ(there[draw].firstInstance, near[draw].firstInstance);
			EXPECT_EQ(there[draw].instanceCount, near[draw].instanceCount);
			// The outline, drawn without instances, is in pixels.
			const float unit = near[draw].instances.empty() ? 16.0F * 3.0F : 1.0F;
			EXPECT_LE(furthestApart(there[draw].vertices, near[draw].vertices), ecs::test::kPlaceRoundingMeters * unit) << "draw " << draw;
			EXPECT_LE(furthestApart(there[draw].instances, near[draw].instances), ecs::test::kPlaceRoundingMeters) << "draw " << draw;
		}
	}
}
