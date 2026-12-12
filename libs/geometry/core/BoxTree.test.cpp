#include "BoxTree.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

	using geometry::BoxTree;
	using geometry::TreeBox;

	// A query finds exactly the boxes it meets, touching ones included, among long thin boxes and small ones mixed.
	TEST(BoxTree, FindsExactlyTheBoxesAQueryMeets) {
		std::vector<TreeBox> boxes;
		std::uint32_t		 state = 12345;
		const auto			 next = [&state](std::uint32_t range) {
			  state = state * 1664525U + 1013904223U;
			  return static_cast<double>((state >> 8U) % range);
		};
		for (int index = 0; index < 300; ++index) {
			const double x = next(1000);
			const double y = next(1000);
			const bool	 isLong = index % 7 == 0;
			boxes.push_back({x, y, x + (isLong ? 400.0 : next(20)), y + next(20)});
		}
		const BoxTree tree(boxes);
		ASSERT_EQ(tree.size(), boxes.size());
		for (int query = 0; query < 60; ++query) {
			const double  x = next(1000);
			const double  y = next(1000);
			const TreeBox box{x, y, x + next(60), y + next(60)};
			std::vector<std::size_t> found;
			tree.each(box, [&](std::size_t item) { found.push_back(item); });
			std::sort(found.begin(), found.end());
			std::vector<std::size_t> expected;
			for (std::size_t item = 0; item < boxes.size(); ++item) {
				if (boxes[item].meets(box)) {
					expected.push_back(item);
				}
			}
			EXPECT_EQ(found, expected) << "query " << query;
		}
	}

	TEST(BoxTree, EmptyAndTouching) {
		const BoxTree empty;
		std::size_t	  visits = 0;
		empty.each({0.0, 0.0, 1.0, 1.0}, [&](std::size_t) { ++visits; });
		EXPECT_EQ(visits, 0U);

		const BoxTree one(std::vector<TreeBox>{{0.0, 0.0, 1.0, 1.0}});
		one.each({1.0, 1.0, 2.0, 2.0}, [&](std::size_t) { ++visits; });
		EXPECT_EQ(visits, 1U) << "boxes sharing a corner meet";
		one.each({1.5, 0.0, 2.0, 1.0}, [&](std::size_t) { ++visits; });
		EXPECT_EQ(visits, 1U);
	}

} // namespace
