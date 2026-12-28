// What the pointer over a waiting mark's badge reads (colony-orders.md, How a mark looks): why it waits, as data; when
// the thing's own drawing of the mark stands in for the badge; and a crate having none once it
// no longer lies where it was marked.

#include "MarkMarkers.h"

#include "BaseShader.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetMarks.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>
#include <ecs/EntityPosition.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/SetDown.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Packaged.h>
#include <ecs/systems/FootprintRectangle.test.h>
#include <sitka/icons/IconService.h>
#include <world/rendering/DrawnFrame.test.h>

#include <gtest/gtest.h>

#include <memory>
#include <vector>

namespace world_sim {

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
