// Tests for the face tone (walls-with-height.md, section 6), worked against the test view config's anchors: west 0.88,
// south 0.56, south-east and east 0.44, for the light at 315 degrees.

#include "assets/FaceTone.h"
#include "assets/AssetRegistry.test.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

using namespace assets;

namespace {

	constexpr float kTolerance = 1.0e-5F;

	// The outward normal of a face looking at `bearingDegrees`, clockwise from north, y down the screen.
	glm::vec2 facing(double bearingDegrees) {
		const double radians = bearingDegrees * std::numbers::pi / 180.0;
		return {static_cast<float>(std::sin(radians)), static_cast<float>(-std::cos(radians))};
	}

	ViewConfig testConfig() {
		EXPECT_TRUE(loadTestViewConfig());
		return GameViewConfig::Get().config();
	}

} // namespace

TEST(FaceTone, Anchors) {
	const ViewConfig config = testConfig();
	EXPECT_NEAR(faceTone(facing(270.0), config), 0.88F, kTolerance);
	EXPECT_NEAR(faceTone(facing(180.0), config), 0.56F, kTolerance);
	EXPECT_NEAR(faceTone(facing(135.0), config), 0.44F, kTolerance);
	EXPECT_NEAR(faceTone(facing(90.0), config), 0.44F, kTolerance);
	EXPECT_EQ(faceTone(facing(180.0), ViewConfig{}), 1.0F) << "no anchors before a config loads: untoned";
}

TEST(FaceTone, AFifthAnchorBends) {
	ViewConfig config = testConfig();
	config.toneAnchors.insert(config.toneAnchors.begin() + 3, ToneAnchor{.bearingDegrees = 225.0F, .tone = 0.6F});
	EXPECT_NEAR(faceTone(facing(225.0), config), 0.6F, kTolerance);
	EXPECT_NEAR(faceTone(facing(202.5), config), 0.58F, kTolerance);
	EXPECT_NEAR(faceTone(facing(247.5), config), 0.74F, kTolerance);
}

TEST(FaceTone, LinearBetween) {
	const ViewConfig config = testConfig();
	EXPECT_NEAR(faceTone(facing(157.5), config), 0.50F, kTolerance);
	EXPECT_NEAR(faceTone(facing(225.0), config), 0.72F, kTolerance);
}

TEST(FaceTone, NorthOfWestAndEast) {
	const ViewConfig config = testConfig();
	EXPECT_NEAR(faceTone(facing(300.0), config), 0.88F, kTolerance);
	EXPECT_NEAR(faceTone(facing(45.0), config), 0.44F, kTolerance);
	EXPECT_NEAR(faceTone(facing(0.0), config), 0.44F, kTolerance) << "due north takes the east tone";
}

TEST(FaceTone, TurnsWithTheLight) {
	ViewConfig config = testConfig();
	config.lightAzimuthDegrees = 270.0F;
	EXPECT_NEAR(faceTone(facing(225.0), config), 0.88F, kTolerance) << "the west anchor turns to 225";
	EXPECT_NEAR(faceTone(facing(135.0), config), 0.56F, kTolerance) << "the south anchor turns to 135";

	// Light 30 past the reference: bearing 20 turns to 20 - 30 = -10, which is 350, past the last anchor.
	config.lightAzimuthDegrees = 345.0F;
	EXPECT_NEAR(faceTone(facing(20.0), config), 0.88F, kTolerance);
	// Light 30 short of it: bearing 350 turns to 350 + 30 = 380, which is 20, before the first anchor.
	config.lightAzimuthDegrees = 285.0F;
	EXPECT_NEAR(faceTone(facing(350.0), config), 0.44F, kTolerance);
}
