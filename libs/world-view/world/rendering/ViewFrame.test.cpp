#include "world/rendering/ViewFrame.h"

#include <gtest/gtest.h>

#include <numbers>

namespace worldview {
	namespace {
		constexpr double kDegree = std::numbers::pi / 180.0;
	}

	TEST(ViewFrameTest, ASpriteShowsTheSideNearestTheWayItFacesOnTheScreen) {
		using enum ecs::CardinalDirection;
		const auto seen = [](double degrees, ecs::CardinalDirection onGround) { return ViewFrame(world::WorldPoint{}, degrees * kDegree).facing(onGround); };
		for (const ecs::CardinalDirection side : {Up, Right, Down, Left}) {
			EXPECT_EQ(seen(0.0, side), side);
			EXPECT_EQ(seen(44.0, side), side);
			EXPECT_EQ(seen(-44.0, side), side);
		}
		EXPECT_EQ(seen(90.0, Right), Down) << "clockwise, east is down the screen";
		EXPECT_EQ(seen(-90.0, Right), Up);
		EXPECT_EQ(seen(180.0, Left), Right);
		EXPECT_EQ(seen(46.0, Up), Right);
	}

	TEST(ViewFrameTest, AnItemsTurnAndAPlaceTurnTogether) {
		const ViewFrame view(world::WorldPoint{} + glm::dvec2(5.0, 5.0), 90.0 * kDegree);
		EXPECT_EQ(view.itemTurn(0), 9000U);
		EXPECT_EQ(view.itemTurn(30000), 3000U);
		const world::WorldPoint east = world::WorldPoint{} + glm::dvec2(7.0, 5.0);
		EXPECT_NEAR(view.meters(east).x, 0.0F, 1e-6F);
		EXPECT_NEAR(view.meters(east).y, 2.0F, 1e-6F);
		EXPECT_LT(world::distanceMeters(view.point(view.meters(east)), east), 1e-6);
	}

} // namespace worldview
