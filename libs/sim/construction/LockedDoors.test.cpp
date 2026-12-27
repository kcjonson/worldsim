#include "LockedDoors.h"

#include "ConstructionWorld.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>

#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

using namespace construction;
using assets::ConstructionRegistry;

namespace {

	class LockedDoorsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			ASSERT_TRUE(ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }
	};

	TEST_F(LockedDoorsTest, TheyAreReadAgainOnlyWhenOneMayHaveChanged) {
		ConstructionWorld		  world;
		const SegmentCommitResult wall =
			world.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "Wood", "Standard", kInvalidFoundation, world.version());
		ASSERT_TRUE(wall.ok());
		ASSERT_TRUE(world.setSegmentState(wall.id, FoundationState::Built));
		LockedDoors locked;
		EXPECT_FALSE(locked.isCurrent(world));
		locked.refresh(world);
		EXPECT_TRUE(locked.isCurrent(world));
		EXPECT_TRUE(locked.ids().empty());

		const OpeningId door = world.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, kInvalidOpening);
		locked.refresh(world);
		ASSERT_TRUE(world.setDoorSetting(door, DoorSetting::LockedClosed));
		EXPECT_FALSE(locked.isCurrent(world)) << "a setting alone";
		locked.refresh(world);
		EXPECT_TRUE(locked.ids().empty()) << "a blueprint";
		world.setOpeningState(door, FoundationState::Built);
		EXPECT_FALSE(locked.isCurrent(world));
		locked.refresh(world);
		EXPECT_EQ(locked.ids(), std::vector<OpeningId>{door});
		EXPECT_TRUE(locked.isCurrent(world));
	}

} // namespace
