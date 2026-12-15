#include "DynamicEntityRenderSystem.h"

#include <ecs/EntityPosition.h>
#include <assets/ItemView.h>
#include <assets/PartsAsset.test.h>
#include <ecs/World.h>
#include <assets/AssetRegistry.test.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/AnimationState.h>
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

#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>
#include <ecs/TestPlanetClock.test.h>

#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/RenderContext.h>
#include <assets/placement/WorldDepthSort.h>

#include <array>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace {

	constexpr const char* kMoverDefName = "Test_RenderedMover";

	class MoverRenderTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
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
			ecs::setPosition(world, entity, at);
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
			world.update(0.016F);
			const auto& data = render.getRenderData();
			return static_cast<std::size_t>(std::count_if(data.begin(), data.end(), [defName](const assets::PlacedEntity& placed) {
				return placed.defName == defName;
			}));
		}

		ecs::World								world;
		ecs::VisionSystem&						vision = world.registerSystem<ecs::VisionSystem>();
		ecs::PlayerVisibilitySystem&			visibility = world.registerSystem<ecs::PlayerVisibilitySystem>();
		worldview::DynamicEntityRenderSystem&	render = world.registerSystem<worldview::DynamicEntityRenderSystem>();
		ecs::EntityID							colonist = ecs::kInvalidEntity;
	};

} // namespace

TEST_F(MoverRenderTest, MoverOutOfEveryColonistsSightIsAbsentFromTheRenderData) {
	addMover({100.0F, 0.0F});
	ASSERT_FALSE(visibility.isVisible({100.0F, 0.0F}));
	EXPECT_EQ(drawn(kMoverDefName), 0U);
}

TEST_F(MoverRenderTest, MoverInsideAColonistsSightIsPresent) {
	addMover({5.0F, 0.0F});
	ASSERT_TRUE(visibility.isVisible({5.0F, 0.0F}));
	EXPECT_EQ(drawn(kMoverDefName), 1U);
}

TEST_F(MoverRenderTest, ColonistsAndThingsThatDoNotMoveAlwaysDraw) {
	addEntity({100.0F, 0.0F}, "Test_RenderedStill");
	ASSERT_FALSE(visibility.isVisible({100.0F, 0.0F}));
	EXPECT_EQ(drawn("Test_RenderedStill"), 1U);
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
			writeDef("Bench", "<parts>" + block("bench", -1.5F, -0.5F, 1.5F, 0.5F, 0.0F, 0.8F) + "</parts><placements>" + place("bench") + "</placements>");
			ASSERT_NE(load("Bench"), nullptr);
		}

		ecs::EntityID add(const char* defName, glm::vec2 at, float radians) {
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, at);
			world.addComponent<ecs::Rotation>(entity, ecs::Rotation{radians});
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			return entity;
		}

		const std::vector<assets::PlacedEntity>& records() {
			world.update(0.016F);
			return render.getRenderData();
		}

		ecs::World							  world;
		ecs::TimeSystem&					  time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem& render = world.registerSystem<worldview::DynamicEntityRenderSystem>();
	};

} // namespace

TEST_F(ItemStripRecordTest, APartsItemIsOneRecordAStripAnchoredByItsLayout) {
	const glm::vec2 at{10.0F, 20.0F};
	add("Bench", at, std::numbers::pi_v<float> / 4.0F);
	const std::vector<assets::PlacedEntity>& data = records();
	assets::AssetRegistry&					 registry = assets::AssetRegistry::Get();
	const assets::ItemLayout* layout = registry.stripLayout(registry.templateId("Bench", {}), assets::turnQuantaFromDegrees(45.0));
	ASSERT_NE(layout, nullptr);
	ASSERT_EQ(layout->layout.strips.size(), 31U);
	ASSERT_EQ(data.size(), layout->layout.strips.size());
	for (uint32_t i = 0; i < data.size(); ++i) {
		const assets::PlacedEntity& record = data[i];
		EXPECT_EQ(record.itemLayout, layout);
		EXPECT_EQ(record.strip, i) << "in the layout's stored order";
		EXPECT_EQ(record.position, at);
		EXPECT_EQ(record.rotation, 0.0F) << "the turn is in the view";
		EXPECT_EQ(record.scale, 1.0F);
		EXPECT_FLOAT_EQ(record.anchorY, at.y + layout->layout.strips[i].anchorLocalY);
		if (i > 0) {
			EXPECT_GE(record.anchorY, data[i - 1].anchorY) << "ascending, so the stable sort keeps them in order";
		}
	}
}

TEST_F(ItemStripRecordTest, TheTurnComesFromTheEntitysRotation) {
	add("Bench", {0.0F, 0.0F}, -std::numbers::pi_v<float> / 2.0F);
	const std::vector<assets::PlacedEntity>& data = records();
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
	for (const assets::PlacedEntity& record : render.getRenderData()) {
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
	const std::vector<assets::PlacedEntity>& data = records();
	ASSERT_FALSE(data.empty());
	const assets::ItemLayout* fresh = registry.stripLayout(registry.templateId("Bench", {}), 4500U);
	for (const assets::PlacedEntity& record : data) {
		EXPECT_EQ(record.itemLayout, fresh) << "the next frame's records carry the layouts made after the clear";
	}
}

// A pending install keeps the layout at its target's turn, while its crate waits and while a colonist carries it, so its
// reference view stays resident (rotatable-placed-items 10); the layout goes once the target is cleared.
TEST_F(ItemStripRecordTest, APendingInstallKeepsTheLayoutAtItsTarget) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	const uint32_t		   bench = registry.templateId("Bench", {});
	const ecs::EntityID	   crate = add("Bench", {0.0F, 0.0F}, 0.0F);
	world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
	(void)records();
	(void)records();
	EXPECT_FALSE(registry.keepsStripLayout(bench, 4500U)) << "no target yet";

	ecs::Packaged* packaged = world.getComponent<ecs::Packaged>(crate);
	packaged->targetPosition = glm::vec2{5.0F, 5.0F};
	packaged->targetRotation = std::numbers::pi_v<float> / 4.0F;
	for (int frame = 0; frame < 3; ++frame) {
		(void)records();
		EXPECT_TRUE(registry.keepsStripLayout(bench, 4500U)) << "waiting, frame " << frame;
	}
	packaged->beingCarried = true;
	for (int frame = 0; frame < 3; ++frame) {
		EXPECT_TRUE(records().empty()) << "a carried crate draws nothing";
		EXPECT_TRUE(registry.keepsStripLayout(bench, 4500U)) << "carried, frame " << frame;
	}
	packaged->targetPosition.reset();
	packaged->targetRotation.reset();
	(void)records();
	(void)records();
	EXPECT_FALSE(registry.keepsStripLayout(bench, 4500U)) << "the target is cleared";
}

// Everything that isn't a parts def is one record as before: rotation forced to 0, no layout.
TEST_F(ItemStripRecordTest, AnEntityThatIsNotAPartsItemIsUntouched) {
	add("Test_RenderedStill", {3.0F, 4.0F}, 1.0F);
	const std::vector<assets::PlacedEntity>& data = records();
	ASSERT_EQ(data.size(), 1U);
	EXPECT_EQ(data.front().itemLayout, nullptr);
	EXPECT_EQ(data.front().strip, 0U);
	EXPECT_EQ(data.front().rotation, 0.0F);
	EXPECT_EQ(data.front().position, glm::vec2(3.0F, 4.0F));
	EXPECT_EQ(data.front().anchorY, 4.0F) << "no template: the anchor is the position";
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

			walker = world.createEntity();
			ecs::setPosition(world, walker, glm::vec2{0.0F, 0.0F});
			world.addComponent<ecs::Rotation>(walker, ecs::Rotation{0.0F});
			world.addComponent<ecs::Appearance>(walker, ecs::Appearance{kWalkerDefName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			world.addComponent<ecs::AnimationState>(walker, ecs::AnimationState{});
			world.addComponent<ecs::Velocity>(walker, ecs::Velocity{{1.0F, 0.0F}});
		}

		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		[[nodiscard]] float phase() { return world.getComponent<ecs::AnimationState>(walker)->phase; }

		// How far one update of `seconds` moves the walk phase at the current speed.
		float phaseAdvance(float seconds) {
			const float before = phase();
			world.update(seconds);
			return phase() - before;
		}

		assets::TempAssetFolder				  folder;
		ecs::World							  world;
		ecs::TimeSystem&					  time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem& render = world.registerSystem<worldview::DynamicEntityRenderSystem>();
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
	world.update(1.0F);
	EXPECT_EQ(phase(), held);
}

TEST_F(WalkPhaseTest, FastSpeedAdvancesThePhaseThreeTimesAsFarAsNormal) {
	time.setSpeed(ecs::GameSpeed::Normal);
	const float normal = phaseAdvance(0.1F);
	world.getComponent<ecs::AnimationState>(walker)->phase = 0.0F;
	time.setSpeed(ecs::GameSpeed::Fast);
	const float fast = phaseAdvance(0.1F);
	ASSERT_GT(normal, 0.0F);
	EXPECT_NEAR(fast, 3.0F * normal, 1e-5F);
}

// The translation gate for the moving things the renderer draws (world-coordinates.md sections 7 and 13): the same
// colonists and camera moved by whole chunks, out to about 10,000 km, give the depth-sorted stream the same positions
// and keys, read from each entity's Location and measured from the camera's chunk.
TEST(DynamicEntityRenderTranslationTest, TheSameColonistsDrawTheSameAtAnyWholeChunkShift) {
	struct Drawn {
		glm::vec2 position{0.0F, 0.0F};
		float	  anchorY = 0.0F;
		bool	  operator==(const Drawn&) const = default;
	};
	const world::WorldPoint					 camera = world::WorldPoint{} + glm::dvec2(507.5, 3.25);
	const std::array<glm::dvec2, 3>			 around{glm::dvec2(2.0, 1.0), glm::dvec2(9.75, -6.5), glm::dvec2(-0.003, 0.004)};
	const auto drawnAt = [&](std::int32_t columns, std::int32_t rows) {
		const auto shifted = [&](world::WorldPoint point) {
			return world::WorldPoint(world::ChunkCoordinate(point.chunk().x + columns, point.chunk().y + rows), point.metersInChunk());
		};
		ecs::World							  world;
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		worldview::DynamicEntityRenderSystem& render = world.registerSystem<worldview::DynamicEntityRenderSystem>();
		for (const glm::dvec2& offset : around) {
			const ecs::EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, shifted(camera + offset));
			world.addComponent<ecs::Rotation>(entity, ecs::Rotation{0.0F});
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{"Test_RenderedColonist", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		}
		world::WorldCamera view;
		view.setCenter(shifted(camera));
		render.setOrigin(view.currentChunk());
		world.update(0.016F);

		const assets::RenderFrame						 frame(view, 1920, 1080, 16.0F);
		const assets::PlacementExecutor					 executor(assets::AssetRegistry::Get());
		const std::unordered_set<world::ChunkCoordinate> processed;
		const assets::DrawBound							 bound = assets::DrawBound::everywhere();
		const assets::RenderContext						 context{
									 .executor = executor,
									 .processedChunks = processed,
									 .dynamicEntities = &render.getRenderData(),
									 .frame = frame,
									 .frameCounter = 1,
									 .drawBound = bound,
									 .dynamicOrigin = frame.origin(render.renderDataOrigin()),
		 };
		assets::WorldDepthGather		   gather;
		std::vector<assets::DepthSortItem> sorted;
		gather.gather(context, {}, sorted);
		std::vector<Drawn> drawn;
		for (const assets::DepthSortItem& item : sorted) {
			drawn.push_back({item.position(), item.anchorY});
		}
		return drawn;
	};

	const std::vector<Drawn> near = drawnAt(0, 0);
	ASSERT_EQ(near.size(), around.size());
	EXPECT_EQ(drawnAt(4, -3), near);
	EXPECT_EQ(drawnAt(19532, 0), near);
	EXPECT_EQ(drawnAt(0, 19532), near);
	EXPECT_EQ(drawnAt(-15000, -11000), near);
}
