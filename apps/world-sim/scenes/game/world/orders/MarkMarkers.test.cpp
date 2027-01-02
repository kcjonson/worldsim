// What the pointer over a waiting mark's badge reads (colony-orders.md, How a mark looks): why it waits, as data; when
// the thing's own drawing of the mark stands in for the badge; and a crate having none once it
// no longer lies where it was marked.

#include "MarkMarkers.h"

#include "BaseShader.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetMarks.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/PlacementExecutor.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/font/FontRenderer.h>
#include <cedar/primitives/Primitives.h>
#include <core/Vec2i64.h>
#include <ecs/EntityPosition.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/SetDown.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Packaged.h>
#include <ecs/systems/FootprintRectangle.test.h>
#include <sitka/icons/IconService.h>
#include <test-support/TempFolder.h>
#include <world/rendering/DrawnFrame.test.h>
#include <world/rendering/TemplateBounds.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {
		constexpr const char* kSignTree = "Mark_Markers_Test_Sign_Tree";

		// Loads a trunk 1 m wide and 2 m tall that draws its own chop mark, with a branch out to the right at its top, over a
		// faint shadow that reaches further every way but up.
		void loadSignTree(const test_support::TempFolder& folder) {
			const std::filesystem::path assetFolder = folder.path() / "SignTree";
			std::filesystem::create_directories(assetFolder);
			std::ofstream(assetFolder / "gen.lua") << "local function box(left, top, right, bottom, alpha)\n"
														"  local p = Path()\n"
														"  p:addVertex(left, top) p:addVertex(right, top)\n"
														"  p:addVertex(right, bottom) p:addVertex(left, bottom)\n"
														"  p:setColor(0.2, 0.3, 0.1, alpha)\n"
														"  asset:addPath(p)\n"
														"end\n"
														"box(-2, -0.5, 3, 1.5, 0.3)\n"
														"box(-0.5, -2, 0.5, 0, 1)\n"
														"box(0.5, -2, 1.5, -1.6, 1)\n"
														"if mark ~= nil then box(-0.2, -1, 0.2, -0.6, 1) end\n";
			std::ofstream(assetFolder / "SignTree.xml") << "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>" << kSignTree
														  << "</defName><assetType>procedural</assetType>"
															 "<generator><scriptPath>gen.lua</scriptPath><marks>chop</marks></generator>"
															 "</AssetDef></AssetDefinitions>";
			assets::AssetRegistry::Get().clear();
			assets::AssetRegistry::Get().loadDefinitionsFromFolder(folder.path().string(), assets::AssetChecks::Game);
		}
	} // namespace

	TEST(MarkMarkers, AWaitingMarkReadsWhyAndAWorkableOneNothing) {
		EXPECT_EQ(markWaitReason(ecs::MarkWait::None, "Axe"), "");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NeedsTool, "Axe"), "Needs: Axe");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NeedsTool, ""), "Needs a tool");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NotRipe, ""), "Not ripe");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::Unreachable, ""), "Can't reach");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NoSpot, ""), "Nowhere to set it down");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::Unseen, ""), "Not seen");
	}

	TEST(MarkMarkers, TheOwnMarkHidesTheBadgeUpCloseAndTheBadgeReturnsFarOut) {
		constexpr float			kPixelsPerMeter = 8.0F;
		constexpr float			kTreeMeters = 10.0F;
		// The zoom at which the tree is exactly as tall on screen as an own mark needs to read.
		constexpr float			kCutoffZoom = assets::kOwnMarkMinScreenHeight / (kTreeMeters * kPixelsPerMeter);
		assets::AssetDefinition oak;
		oak.marks = {"chop"};
		world::WorldCamera camera;

		camera.setZoom(kCutoffZoom * 2.0F);
		EXPECT_FALSE(markBadgeShows(&oak, "chop", kTreeMeters, camera, kPixelsPerMeter)) << "the sign reads: no badge";
		EXPECT_TRUE(markBadgeShows(&oak, "harvest", kTreeMeters, camera, kPixelsPerMeter)) << "a kind it doesn't draw";

		camera.setZoom(kCutoffZoom * 0.9F);
		EXPECT_TRUE(markBadgeShows(&oak, "chop", kTreeMeters, camera, kPixelsPerMeter)) << "too small to read: the badge";

		camera.setZoom(kCutoffZoom * 1.1F);
		EXPECT_FALSE(markBadgeShows(&oak, "chop", kTreeMeters, camera, kPixelsPerMeter)) << "back in: the badge goes again";

		EXPECT_TRUE(markBadgeShows(nullptr, "chop", kTreeMeters, camera, kPixelsPerMeter)) << "no def: the badge";
	}

	// A badge stands on its thing's mesh where it would on its silhouette, turned and scaled as the thing is drawn: with the
	// shadow counted it would float off the thing, and its height would hold the own mark up at the wrong zooms.
	TEST(MarkMarkers, AThingsTopIsItsSilhouettesWithoutBuildingOne) {
		const test_support::TempFolder folder{"mark-markers-top"};
		loadSignTree(folder);
		assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
		const uint32_t				   templateId = registry.templateId(kSignTree, {}, "chop");
		worldview::TemplateBoundsCache boxes;
		constexpr float				   kScale = 1.5F;
		for (const float rotation : {0.0F, 0.4F}) {
			SCOPED_TRACE(rotation);
			const assets::MeshYExtent extent = boxes.drawnExtent(registry, templateId, rotation, kScale);
			if (rotation == 0.0F) {
				EXPECT_FALSE(registry.hasSilhouette(templateId));
			}
			const assets::AssetSilhouette* silhouette = registry.getSilhouette(templateId);
			ASSERT_TRUE(silhouette != nullptr && silhouette->valid);
			const assets::InstanceTransform drawn({0.0F, 0.0F}, rotation, kScale);
			float							highest = std::numeric_limits<float>::max();
			float							lowest = std::numeric_limits<float>::lowest();
			for (const geometry::Ring& ring : silhouette->rings) {
				for (const geometry::Vec2i64& corner : ring) {
					const cedar::Vec2 local = geometry::dequantize(corner);
					const float		  y = drawn.toWorld({local.x, local.y}).y;
					highest = std::min(highest, y);
					lowest = std::max(lowest, y);
				}
			}
			EXPECT_NEAR(extent.minY, highest, 0.02F);
			EXPECT_NEAR(extent.maxY, lowest, 0.02F);
		}
		registry.clear();
	}

	// Drawing marks builds no silhouette, which takes a tree 80 to 230 ms: the first field drawn over a dozen trees froze the
	// game for two seconds (WOR-1995). Nor does the pointer over a waiting one, as it is over the field just drawn: the
	// thing's box stands in until the silhouette is there, which then decides.
	TEST(MarkMarkers, DrawingMarksAndHoveringOneBuildNoSilhouette) {
		const test_support::TempFolder folder{"mark-markers-silhouette"};
		loadSignTree(folder);
		cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
		cedar::Primitives::setViewport(800, 600);
		ecs::GoalTaskRegistry::Get().clear();
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		// Holds no atlas: a reason's words draw nothing, but the plate behind them does.
		auto fonts = std::make_unique<cedar::FontRenderer>();
		cedar::Primitives::setFontRenderer(fonts.get());
		{
			constexpr float			  kScale = 1.5F;
			constexpr float			  kRotation = 0.4F;
			const world::WorldPoint	  treeAt = ecs::test::kLanding;
			assets::PlacementExecutor placement{registry};
			assets::PlacedEntity	  tree{
					 .defName = kSignTree, .offset = assets::ChunkOffset::of(treeAt), .rotation = kRotation, .scale = kScale
			 };
			tree.templateId = registry.templateId(kSignTree, {});
			assets::AsyncChunkPlacementResult chunk{};
			chunk.coord = treeAt.chunk();
			chunk.spatialIndex.insert(tree);
			placement.storeChunkResult(std::move(chunk));
			placement.setMark(treeAt, kSignTree, "chop");
			const uint32_t marked = registry.templateId(kSignTree, {}, "chop");

			const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
			const uint32_t				defNameId = registry.getDefNameId(kSignTree);
			ecs::MarkRegistry			marks;
			marks.mark(entries.findMark("chop"), defNameId, treeAt, 0.0);
			marks.setWait(ecs::placeKey(treeAt, defNameId), ecs::MarkWait::NeedsTool);

			ecs::World						world;
			const ecs::SpawnedHarvestables	spawned;
			worldview::DrawnMovers			movers;
			const HuntSightings				sightings;
			const PlayerSight				sight;
			worldview::TemplateBoundsCache	boxes;
			const sitka::Theme				theme;
			sitka::IconService				icons;
			world::WorldCamera				camera;
			camera.setCenter(treeAt);
			constexpr float kPixelsPerMeter = 8.0F;
			MarkMarkers		markers;
			const auto		drawn = [&](std::optional<glm::vec2> pointer) {
				 cedar::Primitives::beginFrameStats();
				 cedar::Primitives::beginFrame();
				 markers.render({
					 .marks = marks,
					 .entries = entries,
					 .placement = placement,
					 .spawned = spawned,
					 .world = world,
					 .movers = movers,
					 .sightings = sightings,
					 .sight = sight,
					 .boxes = boxes,
					 .camera = camera,
					 .viewportW = 800,
					 .viewportH = 600,
					 .pixelsPerMeter = kPixelsPerMeter,
					 .theme = theme,
					 .icons = icons,
					 .pointer = pointer,
				 });
				 cedar::Primitives::endFrame();
				 return cedar::Primitives::getStats().instanceCount;
			};

			camera.setZoom(0.5F);
			EXPECT_GT(drawn(std::nullopt), 0U) << "too small for its sign to read: the badge";
			EXPECT_FALSE(registry.hasSilhouette(marked)) << "a badge needs only the top";
			camera.setZoom(3.0F);
			EXPECT_EQ(drawn(glm::vec2(10.0F, 10.0F)), 0U) << "its own sign stands in for the badge";
			EXPECT_FALSE(registry.hasSilhouette(marked)) << "the pointer is nowhere near it";
			const assets::InstanceTransform onScreen({400.0F, 300.0F}, kRotation, kScale * kPixelsPerMeter * camera.zoom());
			const glm::vec2					onTrunk = onScreen.toWorld({0.0F, -1.0F});
			const glm::vec2					underBranch = onScreen.toWorld({1.2F, -0.3F});
			EXPECT_GT(drawn(onTrunk), 0U) << "it reads why the mark waits";
			EXPECT_GT(drawn(underBranch), 0U) << "in the box, which is all there is to go by";
			EXPECT_FALSE(registry.hasSilhouette(marked)) << "the hover built one";
			ASSERT_NE(registry.getSilhouette(marked), nullptr);
			EXPECT_GT(drawn(onTrunk), 0U);
			EXPECT_EQ(drawn(underBranch), 0U) << "in the box but not on the tree, now its silhouette is there";
			marks.clear();
		}
		cedar::Primitives::setFontRenderer(nullptr);
		fonts.reset();
		registry.clear();
		ecs::GoalTaskRegistry::Get().clear();
		cedar::Primitives::shutdown();
	}

	// A crate's mark outlasts its pickup, since the site waits on it, and its set-down, install, or end until the site next
	// looks, but stands where the crate was picked up. The badge is there while the crate is drawn there, however far behind
	// the simulation the picture is.
	TEST(MarkMarkers, ACrateHasABadgeOnlyWhileItLiesWhereItWasMarked) {
		cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
		cedar::Primitives::setViewport(800, 600);
		ecs::GoalTaskRegistry::Get().clear();
		assets::AssetRegistry&	registry = assets::AssetRegistry::Get();
		assets::AssetDefinition shelf;
		shelf.defName = "Mark_Markers_Test_Shelf";
		registry.registerTestDefinition(std::move(shelf));
		{
			ecs::World			world;
			const ecs::EntityID crate = world.createEntity();
			world.addComponent<ecs::Packaged>(crate);
			world.addComponent<ecs::Appearance>(crate, ecs::Appearance{"Mark_Markers_Test_Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			ecs::setPosition(world, crate, ecs::test::kLanding);
			const ecs::EntityID carrier = worldview::test::addCarrier(world, ecs::test::kLanding);

			ecs::GoalTask site;
			site.type = ecs::GoalType::Build;
			site.owner = ecs::GoalOwner::ConstructionGoalSystem;
			site.destinationPosition = ecs::test::kLanding;
			const uint64_t					 root = ecs::GoalTaskRegistry::Get().createGoal(std::move(site));
			const assets::EntryLibrary&		 entries = ecs::testing::shippedEntries();
			const std::vector<ecs::RegionThing> things{
				{.kind = entries.findMark("carry_off"),
				 .defNameId = registry.getDefNameId("Mark_Markers_Test_Shelf"),
				 .position = ecs::test::kLanding,
				 .crate = crate}
			};
			ecs::MarkRegistry marks;
			marks.keepRegion(
				{.owner = 5, .rootGoalId = root, .footprint = ecs::rectangleFootprint({-5.0F, -5.0F}, {5.0F, 5.0F})}, things, 0.0
			);
			ASSERT_EQ(marks.size(), 1U);

			const assets::PlacementExecutor placement{registry};
			const ecs::SpawnedHarvestables	spawned;
			worldview::DrawnMovers			movers;
			const HuntSightings				sightings;
			const PlayerSight				sight;
			worldview::TemplateBoundsCache	boxes;
			const sitka::Theme				theme;
			sitka::IconService				icons;
			world::WorldCamera				camera;
			camera.setCenter(ecs::test::kLanding);
			MarkMarkers markers;
			const auto	drawn = [&] {
				 cedar::Primitives::beginFrameStats();
				 cedar::Primitives::beginFrame();
				 markers.render({
					 .marks = marks,
					 .entries = entries,
					 .placement = placement,
					 .spawned = spawned,
					 .world = world,
					 .movers = movers,
					 .sightings = sightings,
					 .sight = sight,
					 .boxes = boxes,
					 .camera = camera,
					 .viewportW = 800,
					 .viewportH = 600,
					 .pixelsPerMeter = 8.0F,
					 .theme = theme,
					 .icons = icons,
				 });
				 cedar::Primitives::endFrame();
				 return cedar::Primitives::getStats().instanceCount;
			};

			worldview::test::showNow(world, movers);
			EXPECT_GT(drawn(), 0U) << "lying on the site";
			worldview::test::lift(world, carrier, crate);
			movers.record(world, 1.0);
			EXPECT_GT(drawn(), 0U) << "lifted, and still lying there in the picture";
			movers.showAt(movers.latest());
			EXPECT_EQ(drawn(), 0U) << "in a colonist's arms";
			ecs::setDownPackage(world, *world.getComponent<ecs::Inventory>(carrier), ecs::test::kLanding, {});
			movers.record(world, 1.0);
			EXPECT_EQ(drawn(), 0U) << "set down, and still in his arms in the picture";
			movers.showAt(movers.latest());
			EXPECT_GT(drawn(), 0U) << "put down again at the same spot";
			ecs::setPosition(world, crate, ecs::test::kLanding + glm::vec2(8.0F, 0.0F));
			EXPECT_EQ(drawn(), 0U) << "set down off the site";
			ecs::setPosition(world, crate, ecs::test::kLanding);
			EXPECT_GT(drawn(), 0U) << "back at the spot";
			world.removeComponent<ecs::Packaged>(crate);
			EXPECT_EQ(drawn(), 0U) << "installed";
			world.addComponent<ecs::Packaged>(crate);
			EXPECT_GT(drawn(), 0U) << "a crate again";
			world.destroyEntity(crate);
			EXPECT_EQ(drawn(), 0U) << "gone";
			marks.clear();
		}
		registry.clearDefinitions();
		ecs::GoalTaskRegistry::Get().clear();
		cedar::Primitives::shutdown();
	}

} // namespace world_sim
