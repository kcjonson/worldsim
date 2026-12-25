#include "world/rendering/ViewFrame.h"

#include "world/rendering/TurnedView.test.h"
#include "world/rendering/globe/GroundCamera.h"

#include <ecs/PlaceRounding.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

namespace worldview {
	namespace {
		using ecs::test::kPlaceRoundingMeters;
		using test::kDegree;
		using test::middleTurning;

		world::GroundTurn groundAt(const world::WorldPoint& middle) {
			world::GroundTurn ground;
			ground.setMiddle(middle);
			return ground;
		}
	} // namespace

	TEST(ViewFrameTest, ASpriteShowsTheSideNearestTheWayItFacesOnTheScreen) {
		using enum ecs::CardinalDirection;
		const world::WorldPoint subject = world::test::pointAt(test::kTurningPlace);
		const auto				seen = [&](double degrees, ecs::CardinalDirection onGround) {
			 return ViewFrame(subject, groundAt(middleTurning(subject, degrees))).at(subject).facing(onGround);
		};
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
		const world::WorldPoint subject = world::test::pointAt(test::kTurningPlace);
		const ViewFrame			view(subject, groundAt(middleTurning(subject, 90.0)));
		EXPECT_EQ(view.at(view.origin()).itemTurn(0), 9000U);
		EXPECT_EQ(view.at(view.origin()).itemTurn(30000), 3000U);
		const world::WorldPoint east = subject + glm::dvec2(2.0, 0.0);
		EXPECT_LT(glm::distance(view.meters(east), glm::vec2(0.0F, 2.0F)), kPlaceRoundingMeters);
		EXPECT_LT(world::distanceMeters(view.point(view.meters(east)), east), static_cast<double>(kPlaceRoundingMeters));
	}

	// An item is laid for the whole half degrees of its place's turn and drawn turned by the rest; a side and a heading
	// follow the turn itself; and at() gives another place's.
	TEST(ViewFrameTest, EachPlaceHasItsOwnTurn) {
		const world::WorldPoint middle = world::test::pointAt(test::kTurningPlace);
		const world::WorldPoint other = middleTurning(middle, -50.7); // which the middle has turned the other way
		const ViewFrame			view(middle, groundAt(middle));
		const StandingView here = view.at(view.origin());
		EXPECT_EQ(here.itemTurn(0), 0U);
		EXPECT_EQ(here.itemRest(), 0.0F);
		const StandingView there = view.at(other);
		EXPECT_EQ(there.position(), view.meters(other));
		EXPECT_EQ(there.itemTurn(0), 5050U);
		EXPECT_NEAR(there.itemRest(), 0.2 * kDegree, 2e-6);
		EXPECT_NEAR(there.heading(0.0F), 50.7 * kDegree, 2e-6);
		EXPECT_EQ(there.facing(ecs::CardinalDirection::Up), ecs::CardinalDirection::Right);
		EXPECT_EQ(here.facing(ecs::CardinalDirection::Up), ecs::CardinalDirection::Up);
	}

	// The ground is drawn by a camera of its own, and what stands on it by the view's footings: they are one picture.
	TEST(ViewFrameTest, TheGroundIsDrawnUnderWhatStandsOnIt) {
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			const world::WorldPoint	  middle = world::test::pointAt(place);
			const world::GroundTurn	  ground = groundAt(middle);
			const globe::GroundCamera camera(
				{.above = glm::dvec3(geometry::globe::directionOf(middle.place())),
				 .radiusMeters = static_cast<double>(world::WorldGrid::active().planet().radiusMillimeters()) * 0.001}
			);
			for (const glm::dvec2 away : {glm::dvec2(3.0, 2.0), glm::dvec2(-700.0, 400.0), glm::dvec2(700.0, -400.0)}) {
				const world::WorldPoint there = middle + away;
				const glm::dvec2		drawn = camera.metersTo(glm::dvec3(geometry::globe::directionOf(there.place())));
				EXPECT_LT(glm::distance(ground.fromMiddle(there), drawn), 1e-4) << place;
				EXPECT_LT(glm::distance(ground.footing(there).meters(there), drawn), 1e-4) << place;
			}
		}
	}

} // namespace worldview
