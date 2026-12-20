// What the pointer over a waiting mark's badge reads (colony-orders.md, How a mark looks): why it waits, as data.

#include "MarkMarkers.h"

#include <gtest/gtest.h>

namespace world_sim {

	TEST(MarkMarkers, AWaitingMarkReadsWhyAndAWorkableOneNothing) {
		EXPECT_EQ(markWaitReason(ecs::MarkWait::None, "Axe"), "");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NeedsTool, "Axe"), "Needs: Axe");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NeedsTool, ""), "Needs a tool");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NotRipe, ""), "Not ripe");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::Unreachable, ""), "Can't reach");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::Unseen, ""), "Not seen");
	}

} // namespace world_sim
