// The night shade's opacity by the sun's height (game-clock.md): none by day, the darkest at and below the night
// elevation, rising without a step between.

#include "NightShade.h"

#include <gtest/gtest.h>

#include <numbers>

namespace {

	assets::NightLook testLook() {
		return {.color = {0.04F, 0.08F, 0.19F, 1.0F}, .darkestOpacity = 0.6F, .nightElevationDegrees = -12.0F};
	}

	double radians(double degrees) {
		return degrees * std::numbers::pi / 180.0;
	}

} // namespace

TEST(NightShadeTest, NoShadeWhileTheSunIsUp) {
	EXPECT_EQ(worldview::nightShadeAlpha(radians(60.0), testLook()), 0.0F);
	EXPECT_EQ(worldview::nightShadeAlpha(radians(0.5), testLook()), 0.0F);
	EXPECT_EQ(worldview::nightShadeAlpha(0.0, testLook()), 0.0F) << "the sun's centre on the horizon";
}

TEST(NightShadeTest, TheDarkestAtAndBelowTheNightElevation) {
	EXPECT_FLOAT_EQ(worldview::nightShadeAlpha(radians(-12.0), testLook()), 0.6F);
	EXPECT_FLOAT_EQ(worldview::nightShadeAlpha(radians(-40.0), testLook()), 0.6F);
	EXPECT_FLOAT_EQ(worldview::nightShadeAlpha(radians(-90.0), testLook()), 0.6F);
}

TEST(NightShadeTest, DuskDeepensSmoothlyFromTheHorizon) {
	const assets::NightLook look = testLook();
	EXPECT_NEAR(worldview::nightShadeAlpha(radians(-6.0), look), 0.3F, 1e-5F) << "half way down, half the shade";
	float previous = 0.0F;
	for (double degrees = -0.25; degrees >= -12.0; degrees -= 0.25) {
		const float alpha = worldview::nightShadeAlpha(radians(degrees), look);
		EXPECT_GT(alpha, previous) << degrees;
		EXPECT_LT(alpha - previous, 0.03F) << "no step at " << degrees;
		previous = alpha;
	}
	// A smoothstep: the shade leaves the horizon and reaches the night slowly.
	EXPECT_LT(worldview::nightShadeAlpha(radians(-1.0), look), 0.6F * (1.0F / 12.0F));
	EXPECT_GT(worldview::nightShadeAlpha(radians(-11.0), look), 0.6F * (11.0F / 12.0F));
}

TEST(NightShadeTest, TheNightElevationSetsWhereNightSettles) {
	assets::NightLook look = testLook();
	look.nightElevationDegrees = -6.0F;
	EXPECT_FLOAT_EQ(worldview::nightShadeAlpha(radians(-6.0), look), 0.6F);
	EXPECT_NEAR(worldview::nightShadeAlpha(radians(-3.0), look), 0.3F, 1e-5F);
}
