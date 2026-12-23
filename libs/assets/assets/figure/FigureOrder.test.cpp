// The explicit rules of a figure's part order that are no other file's: something carried in both arms.

#include "assets/figure/FigureOrder.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

using namespace assets;

// Two thighs beside the torso, each judged against it and against the other by different spheres: the torso is over one
// and under the other, so that is their order, though their own spheres say the reverse.
TEST(FigureOrderTest, PartsEitherSideOfTheSpineTakeTheirOrderFromIt) {
	std::vector<OrderPart> parts(3);
	parts[0].spine = true;
	parts[0].proxies = {{{0.0F, 0.0F, 0.0F}, 0.1F}, {{1.0F, 0.0F, 0.0F}, 0.1F}};
	parts[1].proxies = {{{0.0F, 0.05F, 0.0F}, 0.1F}, {{0.5F, 0.0F, 1.0F}, 0.1F}};
	parts[2].proxies = {{{1.0F, -0.05F, 0.0F}, 0.1F}, {{0.5F, 0.05F, 1.0F}, 0.1F}};
	const ViewProjection front = viewProjection(Viewpoint::Front, ViewConfig{});
	ASSERT_EQ(nearerPart(parts[1].proxies, parts[0].proxies, front), 1);
	ASSERT_EQ(nearerPart(parts[2].proxies, parts[0].proxies, front), -1);
	ASSERT_EQ(nearerPart(parts[2].proxies, parts[1].proxies, front), 1);
	const PartOrder sorted = orderParts(parts, front);
	EXPECT_EQ(sorted.loops, 0);
	EXPECT_EQ(sorted.order, (std::vector<size_t>{2, 0, 1}));
}

TEST(FigureOrderTest, ACarriedThingIsOverTheChestFromTheFrontAndUnderTheBodyFromBehind) {
	// torso, then each arm's upper arm, forearm, and hand, then the thing, a pack, the neck, and the head.
	const size_t				  torso = 0;
	const std::array<ArmParts, 2> arms{ArmParts{.upper = 1, .fore = 2, .hand = 3}, ArmParts{.upper = 4, .fore = 5, .hand = 6}};
	const size_t				  thing = 7;
	const size_t				  pack = 8;
	const size_t				  neck = 9;
	const size_t				  head = 10;
	std::vector<OrderPart>		  parts;
	const auto					  fresh = [&] {
		   parts.assign(11, {});
		   parts[head].after = {neck};
		   parts[torso].torso = true;
		   parts[torso].trunk = true;
		   parts[pack].trunk = true;
		   for (const ArmParts& arm : arms) {
			   parts[arm.upper].arm = parts[arm.fore].arm = parts[arm.hand].arm = true;
		   }
	};
	const auto after = [&](size_t part, size_t other) { return std::ranges::find(parts[part].after, other) != parts[part].after.end(); };

	fresh();
	orderCarried(parts, thing, arms, neck, head, false, true);
	EXPECT_TRUE(after(thing, torso) && after(thing, pack));
	for (const ArmParts& arm : arms) {
		EXPECT_TRUE(parts[arm.upper].arm && !parts[arm.fore].arm && !parts[arm.hand].arm) << "the forearms and hands leave the whole-arm rule";
		EXPECT_TRUE(after(thing, arm.fore)) << "it rests on the forearms";
		EXPECT_TRUE(after(arm.hand, thing) && after(arm.hand, arm.fore) && after(arm.hand, torso)) << "a hand that reaches past it is over it";
		EXPECT_TRUE(after(arm.fore, torso) && after(arm.fore, pack) && after(arm.fore, arm.upper));
		EXPECT_TRUE(after(thing, arm.upper)) << "the arm he leans over it with is under it";
	}
	EXPECT_TRUE(parts[neck].trunk && after(thing, neck));
	EXPECT_FALSE(after(head, thing));

	fresh();
	orderCarried(parts, thing, arms, neck, head, false, false);
	for (const ArmParts& arm : arms) {
		EXPECT_TRUE(after(thing, arm.hand)) << "a hand under something deep is under it";
		EXPECT_FALSE(after(arm.hand, thing));
	}

	fresh();
	orderCarried(parts, thing, arms, neck, head, true, true);
	EXPECT_TRUE(after(torso, thing) && after(pack, thing) && after(neck, thing) && after(head, thing)) << "his back, his head, and what is on his back hide it";
	for (const ArmParts& arm : arms) {
		EXPECT_TRUE(after(thing, arm.fore) && after(arm.hand, thing));
		EXPECT_TRUE(after(arm.upper, arm.fore) && after(arm.upper, thing) && after(arm.upper, arms[0].hand) && after(arm.upper, arms[1].hand));
		EXPECT_TRUE(after(torso, arm.fore) && after(torso, arm.hand));
	}

	// No rule set closes a loop on its own.
	for (const bool back : {false, true}) {
		for (const bool over : {false, true}) {
			fresh();
			orderCarried(parts, thing, arms, neck, head, back, over);
			EXPECT_EQ(orderParts(parts, gameProjection(ViewConfig{})).loops, 0) << back << over;
		}
	}
}
