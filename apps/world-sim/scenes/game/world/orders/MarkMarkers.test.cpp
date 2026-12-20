// How a mark's badge draws as it waits (colony-orders.md, How a mark looks): bright while it can be worked, dimmed
// while it waits, and the pointer over it reads why, as data.

#include "MarkMarkers.h"

#include <gtest/gtest.h>

namespace world_sim {

	TEST(MarkMarkers, AWaitingMarkIsDimmedAndReadsWhy) {
		const MarkBadgeState ready = markBadgeState(ecs::MarkWait::None, "Axe");
		EXPECT_FALSE(ready.dimmed);
		EXPECT_TRUE(ready.reason.empty());

		const auto reads = [](ecs::MarkWait wait, std::string_view tool) {
			const MarkBadgeState state = markBadgeState(wait, tool);
			EXPECT_TRUE(state.dimmed) << ecs::markWaitName(wait);
			return state.reason;
		};
		EXPECT_EQ(reads(ecs::MarkWait::NeedsTool, "Axe"), "Needs an axe");
		EXPECT_EQ(reads(ecs::MarkWait::NeedsTool, "Pickaxe"), "Needs a pickaxe");
		EXPECT_EQ(reads(ecs::MarkWait::NotRipe, ""), "Not ripe");
		EXPECT_EQ(reads(ecs::MarkWait::Unreachable, ""), "Can't reach");
		EXPECT_EQ(reads(ecs::MarkWait::Unseen, ""), "Not seen");
	}

} // namespace world_sim
