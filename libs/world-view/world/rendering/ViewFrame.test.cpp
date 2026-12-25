#include "world/rendering/ViewFrame.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <numbers>

namespace worldview {
	namespace {
		constexpr double kDegree = std::numbers::pi / 180.0;
	}

	TEST(ViewFrameTest, ASpriteShowsTheSideNearestTheWayItFacesOnTheScreen) {
		using enum ecs::CardinalDirection;
		const auto seen = [](double degrees, ecs::CardinalDirection onGround) { return ViewFrame(world::test::origin(), world::GroundTurn(degrees * kDegree)).at(world::test::origin()).facing(onGround); };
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
		const ViewFrame view(world::test::origin() + glm::dvec2(5.0, 5.0), world::GroundTurn(90.0 * kDegree));
		EXPECT_EQ(view.at(view.origin()).itemTurn(0), 9000U);
		EXPECT_EQ(view.at(view.origin()).itemTurn(30000), 3000U);
		const world::WorldPoint east = world::test::origin() + glm::dvec2(7.0, 5.0);
		EXPECT_NEAR(view.meters(east).x, 0.0F, 1e-6F);
		EXPECT_NEAR(view.meters(east).y, 2.0F, 1e-6F);
		EXPECT_LT(world::distanceMeters(view.point(view.meters(east)), east), 1e-6);
	}

	// An item is laid for the whole half degrees of its place's turn and drawn turned by the rest; a side and a heading
	// follow the turn itself; and at() gives another place's.
	TEST(ViewFrameTest, EachPlaceHasItsOwnTurn) {
		world::GroundTurn ground;
		ground.setMiddle(world::test::origin());
		ground.setOwnTurns([](world::WorldPoint place) { return place.chunk().column() == 1 ? 50.7 * kDegree : 0.0; });
		const ViewFrame view(world::test::origin(), ground);
		const StandingView here = view.at(view.origin());
		EXPECT_EQ(here.itemTurn(0), 0U);
		EXPECT_EQ(here.itemRest(), 0.0F);
		const StandingView there = view.at(world::test::origin() + glm::dvec2(600.0, 0.0));
		EXPECT_EQ(there.position(), view.meters(world::test::origin() + glm::dvec2(600.0, 0.0)));
		EXPECT_EQ(there.itemTurn(0), 5050U);
		EXPECT_NEAR(there.itemRest(), 0.2 * kDegree, 1e-6);
		EXPECT_NEAR(there.heading(0.0F), 50.7 * kDegree, 1e-6);
		EXPECT_EQ(there.facing(ecs::CardinalDirection::Up), ecs::CardinalDirection::Right);
		EXPECT_EQ(here.facing(ecs::CardinalDirection::Up), ecs::CardinalDirection::Up);
	}

} // namespace worldview
