#include "world/rendering/SelectionOutline.h"

#include <gtest/gtest.h>

#include <optional>
#include <vector>

namespace {

	// The pieces the cursor draws before each upright of a stream, ascending by anchor, and those left at its end.
	struct Draws {
		std::vector<size_t> before;
		size_t				remaining = 0;
	};

	Draws drawsOver(const std::vector<float>& uprights, float pieceAnchor, bool behindOwner) {
		const std::vector<float>				 anchors{pieceAnchor};
		const std::vector<worldview::ScreenBox> boxes{worldview::ScreenBox{}};
		worldview::OutlineCursor				 cursor;
		cursor.begin(anchors, boxes, behindOwner);
		Draws draws;
		for (const float anchor : uprights) {
			draws.before.push_back(cursor.before(anchor, std::nullopt, false));
		}
		draws.remaining = cursor.remaining();
		return draws;
	}

} // namespace

// An outline at its owner's own key draws after the owner, over it, unless it is behind its owner: then it draws
// before the owner and everything at that key, and after everything behind it.
TEST(OutlineCursorTest, AnOutlineBehindItsOwnerDrawsBeforeTheUprightAtItsKey) {
	const std::vector<float> stream{4.0F, 5.0F, 6.0F}; // behind, the owner, in front
	EXPECT_EQ(drawsOver(stream, 5.0F, false).before, (std::vector<size_t>{0, 0, 1})) << "over its owner";
	EXPECT_EQ(drawsOver(stream, 5.0F, true).before, (std::vector<size_t>{0, 1, 0})) << "behind its owner";

	const Draws alone = drawsOver({5.0F}, 5.0F, true);
	EXPECT_EQ(alone.before, std::vector<size_t>{1}) << "the owner alone in the stream still draws over it";
	EXPECT_EQ(alone.remaining, 0U);
	EXPECT_EQ(drawsOver({4.0F}, 5.0F, true).remaining, 1U) << "with its owner out of the stream it draws at the end";
}
