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
	const auto		pile = pileLayout(pos, "Wood", {}, 1.0F, {1, 1, 1, 1}, cedar::Rect{-0.5F, -0.2F, 1.0F, 0.4F}, {0.4F, 40}, 1);
	ASSERT_EQ(pile.count, 1U);
	EXPECT_FLOAT_EQ(pile.sprites[0].position.x, pos.x);
	EXPECT_FLOAT_EQ(pile.sprites[0].position.y, pos.y);
	EXPECT_FLOAT_EQ(pile.sprites[0].anchorY, pos.y + 0.2F);
}

// A full stack of 0.4 m logs stays a compact heap centered on the entity: sprite centers
// within ~0.5 m of each other, deterministic, and front rows sort in front of back rows.
TEST(PileLayout, FullPileIsCompactAndCentered) {
	const glm::vec2 pos{0.0F, 0.0F};
	const auto		pile = pileLayout(pos, "Wood", {}, 1.0F, {1, 1, 1, 1}, cedar::Rect{-0.5F, -0.2F, 1.0F, 0.4F}, {0.4F, 40}, 40);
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

// What lies flat is keyed at its far edge, so all that stands on it is drawn over it, and the ground it covers holds it
// at any turn.
TEST(PileLayout, WhatLiesFlatIsTurnedAndUnderWhatStandsOnIt) {
	const cedar::Rect		  bounds{-0.4F, -0.3F, 0.8F, 0.6F};
	const worldview::PileItem flat{.worldHeight = 0.05F, .stackSize = 1, .flat = true};
	const cedar::Rect		  covered = worldview::pileBounds(bounds, 1.0F, flat, 1);
	for (const float turn : {-0.7F, 0.0F, 0.5F}) {
		const worldview::PileLayout pile = worldview::pileLayout({5.0F, 5.0F}, "Shirt", {.templateId = 3, .turnRadians = turn}, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}, bounds, flat, 1);
		ASSERT_EQ(pile.count, 1U);
		EXPECT_EQ(pile.sprites[0].templateId, 3U);
		EXPECT_EQ(pile.sprites[0].rotation, turn);
		const cedar::Rect drawn = worldview::turnedBounds(bounds, turn, 1.0F);
		EXPECT_NEAR(pile.sprites[0].anchorY, 5.0F + drawn.y, 1e-5F);
		EXPECT_LE(covered.x, drawn.x + 1e-5F);
		EXPECT_LE(covered.y, drawn.y + 1e-5F);
		EXPECT_GE(covered.x + covered.width, drawn.x + drawn.width - 1e-5F);
		EXPECT_GE(covered.y + covered.height, drawn.y + drawn.height - 1e-5F);
	}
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
