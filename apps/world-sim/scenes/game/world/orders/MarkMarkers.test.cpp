// What the pointer over a waiting mark's badge reads (colony-orders.md, How a mark looks): why it waits, as data; and
// when the thing's own drawing of the mark stands in for the badge.

#include "MarkMarkers.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetMarks.h>

#include <gtest/gtest.h>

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

} // namespace world_sim
