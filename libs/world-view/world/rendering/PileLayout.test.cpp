#include "world/rendering/PileLayout.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>

using worldview::pileLayout;
using worldview::pileSpriteCount;

TEST(PileLayout, SpriteCountFollowsFillFraction) {
	EXPECT_EQ(pileSpriteCount(1, 40), 1U);
	EXPECT_EQ(pileSpriteCount(2, 40), 2U) << "any multi-unit pile shows at least 2";
	EXPECT_EQ(pileSpriteCount(16, 40), 2U);
	EXPECT_EQ(pileSpriteCount(30, 40), 4U);
	EXPECT_EQ(pileSpriteCount(40, 40), 5U);
	EXPECT_EQ(pileSpriteCount(3, 0), 3U) << "unbounded: one per unit";
	EXPECT_EQ(pileSpriteCount(500, UINT32_MAX), 5U);
}

// A single unit draws where a lone dynamic entity draws, its pivot at the entity's position.
TEST(PileLayout, SingleUnitDrawsAtThePosition) {
	const glm::vec2 pos{10.0F, -4.0F};
	const auto		pile = pileLayout(pos, "Wood", 0, 1.0F, {1, 1, 1, 1}, cedar::Rect{-0.5F, -0.2F, 1.0F, 0.4F}, {0.4F, 40}, 1);
	ASSERT_EQ(pile.count, 1U);
	EXPECT_FLOAT_EQ(pile.sprites[0].position.x, pos.x);
	EXPECT_FLOAT_EQ(pile.sprites[0].position.y, pos.y);
	EXPECT_FLOAT_EQ(pile.sprites[0].anchorY, pos.y + 0.2F);
}

// A full stack of 0.4 m logs stays a compact heap centered on the entity: sprite centers
// within ~0.5 m of each other, deterministic, and front rows sort in front of back rows.
TEST(PileLayout, FullPileIsCompactAndCentered) {
	const glm::vec2 pos{0.0F, 0.0F};
	const auto		pile = pileLayout(pos, "Wood", 0, 1.0F, {1, 1, 1, 1}, cedar::Rect{-0.5F, -0.2F, 1.0F, 0.4F}, {0.4F, 40}, 40);
	ASSERT_EQ(pile.count, 5U);
	float sumY = 0.0F;
	for (std::size_t i = 0; i < pile.count; ++i) {
		for (std::size_t j = i + 1; j < pile.count; ++j) {
			const float dx = pile.sprites[i].position.x - pile.sprites[j].position.x;
			const float dy = pile.sprites[i].position.y - pile.sprites[j].position.y;
			EXPECT_LE(std::sqrt(dx * dx + dy * dy), 0.5F);
		}
		if (i > 0) {
			EXPECT_GT(pile.sprites[i].anchorY, pile.sprites[i - 1].anchorY);
		}
		sumY += pile.sprites[i].position.y;
	}
	EXPECT_NEAR(sumY / static_cast<float>(pile.count), 0.0F, 1e-5F);
}

// The ground a pile covers is the rectangle of its sprites, no larger, and grows with the pile.
TEST(PileLayout, BoundsAreTheSpritesRectangle) {
	const cedar::Rect		 bounds{-0.535F, -0.2F, 1.07F, 0.4F};
	const worldview::PileItem wood{0.4F, 40};
	for (const float scale : {1.0F, 0.5F}) {
		const cedar::Rect one = worldview::pileBounds(bounds, scale, wood, 1);
		EXPECT_NEAR(one.width, 1.07F * scale, 1e-5F);
		EXPECT_NEAR(one.height, 0.4F * scale, 1e-5F);
		EXPECT_NEAR(one.x, -0.535F * scale, 1e-5F);
		const cedar::Rect few = worldview::pileBounds(bounds, scale, wood, 4);
		EXPECT_NEAR(few.height, (0.4F + 0.12F) * scale, 1e-5F) << "two logs, a row apart";
		const cedar::Rect full = worldview::pileBounds(bounds, scale, wood, worldview::fullestPile(wood));
		EXPECT_NEAR(full.width, (1.07F + 0.096F) * scale, 1e-5F);
		EXPECT_NEAR(full.height, (0.4F + 0.48F) * scale, 1e-5F);
	}
	const cedar::Rect single = worldview::pileBounds(cedar::Rect{-0.2F, -0.1F, 0.4F, 0.2F}, 1.0F, {0.3F, 1}, worldview::fullestPile({0.3F, 1}));
	EXPECT_NEAR(single.width, 0.4F, 1e-5F);
	EXPECT_NEAR(single.height, 0.2F, 1e-5F);
}
