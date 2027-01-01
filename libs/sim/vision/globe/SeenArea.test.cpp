#include "SeenArea.h"

#include "LaidGround.test.h"
#include "SightFeed.h"
#include "SightTurn.h"

#include <predicates/Predicates.h>
#include <vision/SeenRules.h>
#include <visibility/ForestShape.h>
#include <visibility/SightClip.h>
#include <visibility/SightPolygon.h>
#include <visibility/Visibility.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

using geometry::PointInPolygon;
using geometry::Ring;
using geometry::Vec2i64;
using geometry::globe::Frame;
using geometry::globe::Place;
using geometry::globe::SeenShape;
using geometry::globe::SpaceBox;
using vision::SightRanges;
using vision::globe::SeenArea;
using vision::globe::SightTurn;
using vision::globe::testing::LaidGround;

namespace {

	constexpr std::int64_t kSightMm = 30'000;
	const SightRanges	   kPlainRim = vision::equalRanges(kSightMm);

	Vec2i64 metres(double x, double y) {
		return {std::llround(x * 1000.0), std::llround(y * 1000.0)};
	}

	Ring square(double x, double y, double half) {
		return {metres(x - half, y - half), metres(x + half, y - half), metres(x + half, y + half), metres(x - half, y + half)};
	}

	template <typename Area>
	void drain(Area& seen) {
		for (int tick = 0; tick < 2000 && (seen.shapesPending() > 0 || seen.sweepsWaiting() > 0); ++tick) {
			seen.update();
		}
		ASSERT_EQ(seen.shapesPending(), 0U);
		ASSERT_EQ(seen.sweepsWaiting(), 0U);
	}

	double distanceToOutline(const Vec2i64& point, const Ring& outline) {
		double nearest = 1e300;
		for (std::size_t corner = 0; corner < outline.size(); ++corner) {
			nearest = std::min(nearest, geometry::distanceToSegment(point, outline[corner], outline[(corner + 1) % outline.size()]));
		}
		return nearest;
	}

	// Whether every corner of one ring is in another or within a hair of it.
	void expectHolds(const Ring& outer, const Ring& inner, const char* what) {
		constexpr double kHair = 2.0;
		for (const Vec2i64& corner : inner) {
			EXPECT_TRUE(geometry::pointInPolygon(corner, outer) != PointInPolygon::Outside || distanceToOutline(corner, outer) <= kHair)
				<< what << ": " << distanceToOutline(corner, outer) << " mm out";
		}
	}

	double areaOf(const Ring& ring) {
		double doubled = 0.0;
		for (std::size_t corner = 0; corner < ring.size(); ++corner) {
			doubled += geometry::cross(ring[corner], ring[(corner + 1) % ring.size()]).toDouble();
		}
		return doubled / 2.0;
	}

	SightRanges rangesWithDip(std::int64_t radius, std::size_t first, std::size_t count, std::int64_t deep) {
		SightRanges ranges = vision::equalRanges(radius);
		for (std::size_t side = first; side < first + count; ++side) {
			ranges[side % geometry::kSightSides] = radius - deep;
		}
		return ranges;
	}

	class RoundSeenArea : public ::testing::TestWithParam<vision::globe::testing::Spot> {
	  protected:
		LaidGround ground{GetParam()};
		SeenArea   seen{ground.planet};

		void commit(const Vec2i64& at, std::int64_t radius) { seen.commitNow(ground.eyeAt(at), geometry::sightPolygon({0, 0}, radius)); }
		void queue(const Vec2i64& at, std::int64_t radius) { seen.queue(ground.eyeAt(at), geometry::sightPolygon({0, 0}, radius)); }
		bool isSeen(const Vec2i64& point) const { return seen.isSeen(ground.at(point)); }
	};

	INSTANTIATE_TEST_SUITE_P(Spots, RoundSeenArea, ::testing::ValuesIn(vision::globe::testing::kSpots), [](const auto& given) {
		return std::string(given.param.name);
	});

} // namespace

TEST_P(RoundSeenArea, ALandingGoesInAtOnceAsOneRing) {
	commit(metres(12.0, -7.0), 150'000);
	EXPECT_EQ(seen.ringsRegistered(), 1U);
	EXPECT_EQ(seen.shapesPending(), 0U);
	EXPECT_NEAR(seen.record().squareMeters(), 32.0 * std::sin(std::numbers::pi / 32.0) * 150.0 * 150.0, 5.0);
	for (int step = 0; step < 32; ++step) {
		const double angle = step * std::numbers::pi / 16.0 + 0.01;
		EXPECT_TRUE(isSeen(metres(12.0 + 149.7 * std::cos(angle), -7.0 + 149.7 * std::sin(angle))));
		EXPECT_FALSE(isSeen(metres(12.0 + 150.01 * std::cos(angle), -7.0 + 150.01 * std::sin(angle))));
	}
}

TEST_P(RoundSeenArea, WhatWaitsIsSeenButNotInTheRecord) {
	commit({0, 0}, 5'000);
	queue(metres(20.0, 0.0), 5'000);
	const std::uint64_t before = seen.epoch();
	EXPECT_TRUE(isSeen(metres(20.0, 0.0)));
	EXPECT_TRUE(seen.covers(ground.places(square(20.0, 0.0, 2.0))));
	EXPECT_FALSE(seen.record().holds(ground.at(metres(20.0, 0.0))));
	seen.update();
	EXPECT_TRUE(seen.record().holds(ground.at(metres(20.0, 0.0))));
	EXPECT_NE(seen.epoch(), before);
	EXPECT_EQ(seen.shapesPending(), 0U);

	// The same ground again adds nothing.
	const std::size_t rings = seen.ringsRegistered();
	queue(metres(20.5, 0.0), 3'000);
	seen.update();
	EXPECT_EQ(seen.ringsRegistered(), rings);
	EXPECT_EQ(seen.shapesDropped(), 1U);
}

// A shape that adds sixteen pieces registers twelve and then four, and nothing is cut while twelve wait; the tests go on
// meanwhile.
TEST_P(RoundSeenArea, TwelvePiecesATickAndTestsWhileTheyWait) {
	constexpr int kSpokes = 16;
	commit({0, 0}, 5'000);
	const Frame middle = ground.eyeAt({0, 0});
	for (int spoke = 0; spoke < kSpokes; ++spoke) {
		const double angle = spoke * 2.0 * std::numbers::pi / kSpokes;
		const auto	 corner = [&](double along, double across) {
			  return metres(along * std::cos(angle) - across * std::sin(angle), along * std::sin(angle) + across * std::cos(angle));
		};
		const Frame eye = ground.eyeAt(corner(20.0, 0.0));
		seen.commitNow(eye, ground.ringFrom(eye, Ring{corner(3.0, -4.0), corner(45.0, -4.0), corner(45.0, 4.0), corner(3.0, 4.0)}));
	}
	seen.update();
	const std::size_t landed = seen.ringsRegistered();
	seen.queue(middle, geometry::sightPolygon({0, 0}, kSightMm));
	queue(metres(100.0, 0.0), 5'000);
	seen.update();
	EXPECT_EQ(seen.lastTickWork().shapesTested, 2U);
	EXPECT_EQ(seen.lastTickWork().shapesCut, 1U);
	EXPECT_EQ(seen.lastTickWork().piecesRegistered, vision::kSeenPiecesRegisteredPerTick);
	EXPECT_EQ(seen.pending().piecesWaiting, kSpokes - vision::kSeenPiecesRegisteredPerTick);
	EXPECT_EQ(seen.pending().shapesWaiting, 1U);
	const std::size_t droppedBefore = seen.shapesDropped();
	for (int covered = 0; covered < 10; ++covered) {
		queue(metres(-2.0 + 0.4 * covered, 0.0), 1'500);
	}
	seen.update();
	EXPECT_EQ(seen.shapesDropped(), droppedBefore + 10);
	EXPECT_EQ(seen.ringsRegistered(), landed + kSpokes + 1);
	EXPECT_EQ(seen.shapesPending(), 0U);
	for (int between = 0; between < kSpokes; ++between) {
		const double angle = (between + 0.5) * 2.0 * std::numbers::pi / kSpokes;
		EXPECT_TRUE(isSeen(metres(25.0 * std::cos(angle), 25.0 * std::sin(angle))));
	}
}

TEST_P(RoundSeenArea, AnswersAcrossTheRecordAndWhatWaits) {
	commit({0, 0}, 10'000);
	queue(metres(40.0, 0.0), 10'000);
	queue(metres(15.0, 0.0), 10'000);
	const std::vector<Place> across = ground.places(Ring{metres(-5.0, -1.0), metres(20.0, -1.0), metres(20.0, 1.0), metres(-5.0, 1.0)});
	const std::vector<Place> past = ground.places(Ring{metres(-5.0, -1.0), metres(28.0, -1.0), metres(28.0, 1.0), metres(-5.0, 1.0)});
	const Place				 west = ground.at({0, 0});
	const auto				 last = [&](const Vec2i64& to) {
		  return seen.lastSeenToward(west, ground.at(to));
	};
	for (const bool committed : {false, true}) {
		EXPECT_TRUE(seen.covers(across)) << committed;
		EXPECT_FALSE(seen.covers(past)) << committed;
		EXPECT_EQ(last(metres(45.0, 0.0)), std::optional(ground.at(metres(45.0, 0.0))));
		const std::optional<Place> farther = last(metres(80.0, 0.0));
		ASSERT_TRUE(farther.has_value());
		EXPECT_NEAR(static_cast<double>(ground.frame.toMillimeters(*farther).x), 50'000.0, 50.0);
		EXPECT_FALSE(seen.lastSeenToward(ground.at(metres(0.0, 50.0)), ground.at(metres(40.0, 50.0))).has_value());
		drain(seen);
	}
}

TEST_P(RoundSeenArea, SeenBoxesHoldEverythingSeen) {
	commit(metres(20.0, 5.0), 150'000);
	queue(metres(300.0, 0.0), 10'000);
	const auto boxAt = [&](const Vec2i64& point) {
		return geometry::globe::boxRound(ground.planet, std::vector{ground.at(point)});
	};
	const auto anySeen = [&](const Vec2i64& point) {
		return seen.record().anySeenBox(boxAt(point), {}) || seen.anyPendingBox(boxAt(point));
	};
	std::mt19937 random(7);
	int			 held = 0;
	for (int sample = 0; sample < 2'000; ++sample) {
		const Vec2i64 point{
			static_cast<std::int64_t>(random() % 700'000) - 350'000, static_cast<std::int64_t>(random() % 400'000) - 200'000
		};
		if (isSeen(point)) {
			++held;
			EXPECT_TRUE(anySeen(point));
		}
	}
	EXPECT_GT(held, 300);
	EXPECT_FALSE(anySeen(metres(1'000.0, 0.0)));
}

// The boxes hold every change to the record's edge, once each, and stay few whoever reads them.
TEST_P(RoundSeenArea, ChangedBoxesHoldEveryChangeOfTheEdge) {
	const auto cornersOfTheEdge = [&] {
		std::set<Place>			 out;
		const std::vector<Place> round = ground.places(square(0.0, 0.0, 500.0));
		for (const geometry::globe::Segment& edge : seen.record().mesh().meshEdgesNear(geometry::globe::boxRound(ground.planet, round))) {
			out.insert({edge.start, edge.end});
		}
		return out;
	};
	const auto isIn = [&](const std::vector<SpaceBox>& boxes, const Place& place) {
		const SpaceBox spot = geometry::globe::boxAt(ground.planet, directionOf(place));
		return std::ranges::any_of(boxes, [&](const SpaceBox& box) { return box.meets(spot); });
	};
	commit({0, 0}, kSightMm);
	std::vector<SpaceBox> boxes;
	seen.takeChangedBoxes(boxes);
	ASSERT_EQ(boxes.size(), 1U);
	// A cut may move an edge by its rounding, so the box is a little larger than the shape's.
	const SpaceBox shapeBox = SeenShape(ground.planet, ground.eyeAt({0, 0}), geometry::sightPolygon({0, 0}, kSightMm)).box;
	EXPECT_EQ(boxes.front().low, shapeBox.low - glm::i64vec3(2));
	EXPECT_EQ(boxes.front().high, shapeBox.high + glm::i64vec3(2));
	std::mt19937 random(3);
	for (int shape = 0; shape < 40; ++shape) {
		const std::set<Place> before = cornersOfTheEdge();
		queue({static_cast<std::int64_t>(random() % 200'000) - 100'000, static_cast<std::int64_t>(random() % 200'000) - 100'000}, 12'000);
		seen.update();
		boxes.clear();
		seen.takeChangedBoxes(boxes);
		std::vector<Place> changed;
		std::ranges::set_symmetric_difference(before, cornersOfTheEdge(), std::back_inserter(changed));
		for (const Place& corner : changed) {
			EXPECT_TRUE(isIn(boxes, corner));
		}
		drain(seen);
		boxes.clear();
		seen.takeChangedBoxes(boxes);
	}
	const auto middleOf = [](int shape) {
		return metres(20.0 * (shape % 20), 300.0 + 20.0 * (shape / 20));
	};
	for (int shape = 0; shape < 300; ++shape) {
		commit(middleOf(shape), 6'000);
	}
	boxes.clear();
	seen.takeChangedBoxes(boxes);
	EXPECT_LE(boxes.size(), vision::kSeenChangedBoxesMost);
	EXPECT_GT(boxes.size(), 1U);
	for (int shape = 0; shape < 300; ++shape) {
		EXPECT_TRUE(isIn(boxes, ground.at(middleOf(shape)))) << shape;
	}
}

// As far as it runs, the hull of every rim he had on it.
TEST_P(RoundSeenArea, ALegIsTheHullOfItsRims) {
	const Frame								 start = ground.eyeAt(metres(3.0, -2.0));
	const SightRanges						 first = rangesWithDip(29'950, 4, 6, 3'000);
	const SightRanges						 second = rangesWithDip(29'950, 36, 8, 4'000);
	Ring									 corners;
	for (int step = 0; step <= 40; ++step) {
		const Place		   at = start.toPlace(Vec2i64{250 * step, 40 * step});
		const Vec2i64	   middle = start.toMillimeters(at);
		const SightRanges& ranges = step < 20 ? first : second;
		ASSERT_TRUE(seen.setOpenLeg(1, start, {start, at, ranges}, std::nullopt));
		std::ranges::copy(vision::rimOf(middle, ranges), std::back_inserter(corners));
		ASSERT_EQ(seen.pendingInOrder().size(), 1U);
		const Ring hull = geometry::convexHull(corners);
		expectHolds(seen.pendingInOrder().front()->outline, hull, "the hull");
		expectHolds(hull, seen.pendingInOrder().front()->outline, "the leg");
	}
	EXPECT_TRUE(seen.isSeen(start.toPlace(metres(35.0, 1.6))));
	seen.closeLeg(1);
	drain(seen);
	EXPECT_EQ(seen.registrations(SeenArea::Origin::Leg), 1U);
}

// Whichever way north is at each eye: a leg holds what was seen from everywhere on it, and what was drawn when it began.
TEST_P(RoundSeenArea, ALegHoldsEveryRimOnIt) {
	const auto rimAt = [&](const Frame& eye, const SightRanges& ranges) {
		return vision::rimOf({0, 0}, ranges);
	};
	const Frame								   start = ground.eyeAt(metres(-8.0, 0.4));
	const Frame								   before = ground.eyeAt(metres(-9.0, 0.2));
	const SightRanges						   drawn = rangesWithDip(29'000, 50, 9, 6'000);
	std::vector<std::pair<Frame, SightRanges>> looks;
	looks.emplace_back(before, drawn);
	std::mt19937 random(5);
	for (int step = 0; step <= 16; ++step) {
		// Shorter to the ground's east, whichever sides those are here.
		const Frame	  eye = ground.eyeAt(metres(-8.0 + step, 0.4));
		const Vec2i64 east = eye.toMillimeters(ground.at(metres(20.0, 0.4)));
		SightRanges	  ranges = vision::equalRanges(29'950);
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			const Vec2i64 normal{geometry::kSightSideNormals[side][0], geometry::kSightSideNormals[side][1]};
			if (geometry::dot(normal, east).toDouble() >
				0.9 * static_cast<double>(geometry::kSightSideNormalScale) * std::hypot(east.x, east.y)) {
				ranges[side] -= 4'000 + static_cast<std::int64_t>(random() % 50);
			}
		}
		looks.emplace_back(eye, ranges);
		const Place eyePlace = eye.origin();
		ASSERT_TRUE(seen.setOpenLeg(1, start, {eye, eyePlace, ranges}, SeenArea::Rim{before, before.origin(), drawn}));
	}
	const Ring& leg = seen.pendingInOrder().front()->outline;
	for (const auto& [eye, ranges] : looks) {
		expectHolds(leg, geometry::globe::carried(eye, start, rimAt(eye, ranges)), "a rim");
	}
	// No further than the farthest saw.
	EXPECT_FALSE(isSeen(metres(8.0 + 26.1, 0.4)));
	EXPECT_FALSE(isSeen(metres(-39.1, 0.2)));
}

TEST_P(RoundSeenArea, ALegTooLongOrWithTooManyCornersIsLeftAsItWas) {
	const Frame start = ground.eyeAt({0, 0});
	const Place far = start.toPlace(Vec2i64{SeenArea::kLegReachMillimeters + 10, 0});
	ASSERT_TRUE(seen.setOpenLeg(1, start, {start, start.origin(), kPlainRim}, std::nullopt));
	const Ring began = seen.pendingInOrder().front()->outline;
	EXPECT_FALSE(seen.setOpenLeg(1, start, {start, far, kPlainRim}, std::nullopt));
	EXPECT_EQ(seen.pendingInOrder().front()->outline, began);

	bool refused = false;
	Ring before;
	for (int step = 1; step < 400 && !refused; ++step) {
		before = seen.pendingInOrder().front()->outline;
		const double angle = 0.05 * step;
		const Place	 at = start.toPlace(metres(40.0 * std::cos(angle), 40.0 * std::sin(angle)));
		refused = !seen.setOpenLeg(
			1, start, {start, at, rangesWithDip(29'950, static_cast<std::size_t>(step) * 5, 3, 2'000 + 37 * (step % 11))}, std::nullopt
		);
	}
	ASSERT_TRUE(refused);
	EXPECT_EQ(seen.pendingInOrder().front()->outline, before);
}

// What a turned rim holds the first one holds too, for any turn.
TEST(SightTurn, SidesTurnedAreInsideTheOldOnes) {
	const LaidGround ground(vision::globe::testing::kSpots[3]);
	std::mt19937	 random(9);
	const auto		 coordinate = [&] {
		  return static_cast<std::int64_t>(random() % 40'000) - 20'000;
	};
	double least = 1.0;
	for (int pair = 0; pair < 300; ++pair) {
		const Frame		from = ground.eyeAt({coordinate(), coordinate()});
		const Frame		to = ground.eyeAt({coordinate(), coordinate()});
		const SightTurn turn(from, to);
		SightRanges		ranges{};
		std::ranges::generate(ranges, [&] { return 20'000 + static_cast<std::int64_t>(random() % 10'000); });
		const Ring before = turn.ring(geometry::forestShape({0, 0}, ranges));
		const Ring after = geometry::forestShape({0, 0}, turn.sides(ranges));
		expectHolds(before, after, "a turned side");
		least = std::min(least, areaOf(after) / areaOf(before));
	}
	EXPECT_GT(least, 0.6); // it is no use if it is empty
	const Frame here = ground.eyeAt(metres(5.0, 5.0));
	EXPECT_EQ(SightTurn(here, here).sides(kPlainRim), kPlainRim);
}

// Sides are read as they stand while a turn moves them no more than a centimetre along at sight's length: turned, every one
// would come out nearer, and past that they would be read where they no longer are.
TEST(SightTurn, KeepsSidesUpToACentimetreAlong) {
	const LaidGround  ground(vision::globe::testing::kSpots[0]);
	const Frame		  here = ground.eyeAt({0, 0});
	const SightRanges ranges = rangesWithDip(kSightMm, 4, 6, 3'000);
	for (const double alongMm : {-8.0, 8.0}) {
		SightTurn turn(here, here);
		turn.sine = alongMm / static_cast<double>(kSightMm);
		EXPECT_TRUE(turn.keepsSides()) << alongMm << " mm along";
		EXPECT_EQ(turn.sides(ranges), ranges);
	}
	for (const double alongMm : {-10.0, 10.0}) {
		SightTurn turn(here, here);
		turn.sine = alongMm / static_cast<double>(kSightMm);
		EXPECT_FALSE(turn.keepsSides()) << alongMm << " mm along";
	}
}

namespace {

	// Latitude and longitude, of places with a quarter or half of the planet between them, along the equator, up a meridian, and
	// over a pole. The two frames of some have no axis that leans the other's way at all.
	const std::vector<std::pair<double, double>> kFarApart{
		{0.0, 0.0},
		{0.0, 90.0},
		{0.0, 180.0},
		{0.0, -90.0},
		{45.0, 0.0},
		{45.0, 90.0},
		{45.0, 180.0},
		{-45.0, 180.0},
		{90.0, 0.0},
		{-90.0, 0.0},
	};

} // namespace

TEST(SightTurn, IsATurnHoweverFarItIs) {
	const geometry::globe::Planet planet(vision::globe::testing::kSmallPlanet);
	const auto					  frameAt = [&](const std::pair<double, double>& spot) {
		   return Frame(planet, geometry::globe::placeAtLatitudeLongitude(planet, spot.first, spot.second));
	};
	for (const auto& from : kFarApart) {
		for (const auto& to : kFarApart) {
			const SightTurn there(frameAt(from), frameAt(to));
			const SightTurn back(frameAt(to), frameAt(from));
			EXPECT_NEAR(std::hypot(there.cosine, there.sine), 1.0, 1e-9);
			EXPECT_NEAR(there.cosine, back.cosine, 1e-9);
			EXPECT_NEAR(there.sine, -back.sine, 1e-9);
		}
	}
}

// Wherever he is put down he sees where he stands, though vision's last build is still that of where he was.
TEST(SightTurn, AfterAJumpAnywhereHisOwnPlaceIsSeen) {
	const geometry::globe::Planet planet(vision::globe::testing::kSmallPlanet);
	const SightRanges			  ranges = rangesWithDip(kSightMm, 4, 6, 3'000);
	for (const auto& [fromLatitude, fromLongitude] : kFarApart) {
		for (const auto& [toLatitude, toLongitude] : kFarApart) {
			const Frame				 from(planet, geometry::globe::placeAtLatitudeLongitude(planet, fromLatitude, fromLongitude));
			const Frame				 to(planet, geometry::globe::placeAtLatitudeLongitude(planet, toLatitude, toLongitude));
			SeenArea				 seen(planet);
			vision::globe::SightFeed feed;
			feed.follow(seen, 1, from, {.buildRevision = 1, .eye = &from, .sightMm = kSightMm, .ranges = &ranges}, 500, 400);
			feed.follow(seen, 1, to, {.buildRevision = 1, .eye = &from, .sightMm = kSightMm, .ranges = &ranges}, 500, 400);
			feed.leave(seen, 1);
			for (const Vec2i64& way : {Vec2i64{25'000, 0}, Vec2i64{0, 25'000}, Vec2i64{-25'000, 0}, Vec2i64{0, -25'000}}) {
				EXPECT_TRUE(seen.isSeen(to.toPlace(way))) << toLatitude << ", " << toLongitude << " toward " << way.x << ", " << way.y;
			}
			EXPECT_TRUE(seen.isSeen(to.origin())) << fromLatitude << ", " << fromLongitude << " to " << toLatitude << ", " << toLongitude;
		}
	}
}

namespace {

	// A long way to the ground's east, as it lies from an eye.
	Vec2i64 eastFrom(const LaidGround& ground, const Frame& eye) {
		const Vec2i64 here = ground.frame.toMillimeters(eye.origin());
		return eye.toMillimeters(ground.at(here + Vec2i64{100'000, 0}));
	}

	// A wood that way thins sight.
	SightRanges thinnedToward(const Vec2i64& way) {
		SightRanges	 ranges = kPlainRim;
		const double length = std::hypot(static_cast<double>(way.x), static_cast<double>(way.y));
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			const Vec2i64 normal{geometry::kSightSideNormals[side][0], geometry::kSightSideNormals[side][1]};
			const double  cosine = geometry::dot(normal, way).toDouble() / length / static_cast<double>(geometry::kSightSideNormalScale);
			ranges[side] -= std::llround(6'000.0 * std::max(0.0, cosine));
		}
		return ranges;
	}

	// The rim drawn round him in the open is ground he has seen.
	void expectDrawnIsSeen(const SeenArea& seen, const vision::globe::SightFeed& feed, const Frame& builtFrom, const Frame& here) {
		auto offsets = feed.drawnOffsets();
		ASSERT_TRUE(offsets.has_value());
		// Less what rounding on the edge itself may take.
		for (std::int64_t& offset : *offsets) {
			offset -= 2;
		}
		for (const Vec2i64& corner : SightTurn(builtFrom, here).ring(geometry::forestShape({0, 0}, vision::rangesOfOffsets(*offsets)))) {
			EXPECT_TRUE(seen.isSeen(here.toPlace(corner)));
		}
	}

	// Colonists walked over the ground as vision has them walk, their builds behind them, and what they must have seen by it: what
	// is seen from each spot they were at, worked out flat.
	class Walks {
	  public:
		Walks(const LaidGround& ground, std::vector<geometry::OccluderSegment> walls, bool forest)
			: seen(ground.planet),
			  ground(ground),
			  walls(std::move(walls)),
			  forest(forest) {
			seen.setSightBuilder([this](const Frame& eye, std::int64_t, const SightRanges& rim, std::span<const construction::OpeningId>) {
				SightRanges ranges = rangesAt(eastFrom(this->ground, eye));
				std::ranges::transform(ranges, rim, ranges.begin(), [](std::int64_t one, std::int64_t other) {
					return std::max(geometry::kForestShapeLeastRangeMm, std::min(one, other));
				});
				return SeenArea::BuiltSight{look({0, 0}, ranges, this->ground.edgesFrom(eye, this->walls)), ranges};
			});
		}

		void walk(std::uint64_t id, const std::vector<Vec2i64>& corners, std::int64_t stepMm) {
			vision::globe::SightFeed feed;
			std::uint64_t			 revision = 0;
			std::optional<Vec2i64>	 builtAt;
			SightRanges				 ranges{};
			std::optional<Frame>	 eye;
			Ring					 inSight;
			for (std::size_t corner = 0; corner + 1 < corners.size(); ++corner) {
				const Vec2i64 way = corners[corner + 1] - corners[corner];
				const auto	  steps = static_cast<std::int64_t>(std::hypot(way.x, way.y)) / stepMm;
				for (std::int64_t step = 0; step <= steps; ++step) {
					const Vec2i64 at = corners[corner] + Vec2i64{way.x * step / steps, way.y * step / steps};
					looks.emplace_back(at, look(at, rangesAt(kEast), walls));
					if (!builtAt.has_value() || geometry::distanceToSegment(at, *builtAt, *builtAt) > 500.0) {
						builtAt = at;
						++revision;
						eye = ground.eyeAt(at);
						ranges = rangesAt(eastFrom(ground, *eye));
						inSight = geometry::starClippedToConvex(
							geometry::computeVisibilityPolygon({0, 0}, kSightMm + 700, ground.edgesFrom(*eye, walls)),
							{0, 0},
							vision::rimOf({0, 0}, ranges)
						);
					}
					const bool walled = std::ranges::any_of(walls, [&](const geometry::OccluderSegment& edge) {
						return geometry::withinDistanceOfSegment(*builtAt, edge.a, edge.b, kSightMm + 700);
					});
					feed.follow(
						seen,
						id,
						ground.eyeAt(at),
						{.buildRevision = revision,
						 .polygonRevision = revision,
						 .eye = &*eye,
						 .sightMm = kSightMm,
						 .ranges = &ranges,
						 .inSight = walled ? &inSight : nullptr,
						 .opaqueWallInReach = walled},
						500,
						400
					);
					if (walls.empty()) {
						expectDrawnIsSeen(seen, feed, *eye, ground.eyeAt(at));
					}
					seen.update();
				}
			}
			feed.leave(seen, id);
			legs += feed.legsOpened();
		}

		// The spots further than `reach` from the edge of what they must have seen are seen or not as they must be.
		void expectSeen(double halfMetres, double reach) {
			drain(seen);
			int			 inside = 0;
			int			 outside = 0;
			std::mt19937 random(1);
			const auto	 span = static_cast<std::uint32_t>(halfMetres * 2000.0);
			const auto	 anywhere = [&] {
				  return static_cast<std::int64_t>(random() % span) - span / 2;
			};
			const auto compare = [&](const Vec2i64& point) {
				const bool must = wasInSight(point);
				for (int way = 0; way < 8; ++way) {
					const double turn = way * std::numbers::pi / 4.0;
					if (wasInSight(point + Vec2i64{std::llround(reach * std::cos(turn)), std::llround(reach * std::sin(turn))}) != must) {
						return;
					}
				}
				++(must ? inside : outside);
				EXPECT_EQ(seen.isSeen(ground.at(point)), must) << point.x << ", " << point.y;
			};
			for (int sample = 0; sample < 3'000; ++sample) {
				compare({anywhere(), anywhere()});
			}
			// And close by the edge, where a difference would be.
			for (int sample = 0; sample < 1'000; ++sample) {
				const Vec2i64 from{anywhere(), anywhere()};
				const Vec2i64 to{anywhere(), anywhere()};
				if (wasInSight(from) == wasInSight(to)) {
					continue;
				}
				Vec2i64 low = from;
				Vec2i64 high = to;
				while (std::max(std::abs(high.x - low.x), std::abs(high.y - low.y)) > 1) {
					const Vec2i64 middle{(low.x + high.x) / 2, (low.y + high.y) / 2};
					(wasInSight(middle) == wasInSight(from) ? low : high) = middle;
				}
				const Vec2i64 way = to - from;
				const double  share = 1.5 * reach / std::hypot(way.x, way.y);
				const Vec2i64 off{std::llround(share * static_cast<double>(way.x)), std::llround(share * static_cast<double>(way.y))};
				compare(low - off);
				compare(high + off);
			}
			EXPECT_GT(inside, 500);
			EXPECT_GT(outside, 500);
		}

		SeenArea	seen;
		std::size_t legs = 0;

	  private:
		static constexpr Vec2i64 kEast{100'000, 0};

		SightRanges rangesAt(const Vec2i64& east) const { return forest ? thinnedToward(east) : kPlainRim; }

		static Ring look(const Vec2i64& eye, const SightRanges& ranges, const std::vector<geometry::OccluderSegment>& edges) {
			return geometry::starClippedToConvex(
				geometry::computeVisibilityPolygon(eye, std::ranges::max(ranges), edges), eye, vision::rimOf(eye, ranges)
			);
		}

		bool wasInSight(const Vec2i64& point) const {
			return std::ranges::any_of(looks, [&](const auto& look) {
				return geometry::withinDistanceOfSegment(point, look.first, look.first, kSightMm) &&
					   geometry::pointInPolygon(point, look.second) != PointInPolygon::Outside;
			});
		}

		LaidGround							   ground;
		std::vector<geometry::OccluderSegment> walls;
		bool								   forest;
		std::vector<std::pair<Vec2i64, Ring>>  looks;
	};

	// How far apart what is seen and what was in sight may lie. Seen is a little less by itself, and over a pole the 64 sides of a rim face other ways than those worked
	// out flat, and a side's middle is 36 mm nearer than its ends.
	constexpr double kSeenWithinMm = static_cast<double>(vision::kSeenSlackMm) + 45.0;

	const std::vector<Vec2i64> kOpenWalk{metres(-40.0, -9.0), metres(-10.0, 2.0), metres(12.0, 1.0), metres(20.0, 25.0), metres(-6.0, 0.7)};

} // namespace

TEST_P(RoundSeenArea, AWalkInTheOpenSeesAllThatWasInSight) {
	Walks walks(ground, {}, false);
	walks.walk(1, kOpenWalk, 133);
	walks.walk(2, {metres(30.0, 30.0), metres(-20.0, -30.0)}, 333);
	walks.expectSeen(90.0, kSeenWithinMm);
	EXPECT_LE(walks.legs, 20U) << "a leg runs on while he walks straight";
}

TEST_P(RoundSeenArea, AWalkByAWoodSeesAllThatWasInSight) {
	Walks walks(ground, {}, true);
	walks.walk(1, kOpenWalk, 133);
	walks.expectSeen(90.0, kSeenWithinMm);
}

// Past a wall with a doorway, and through it.
TEST_P(RoundSeenArea, AWalkThroughADoorwaySeesAllThatWasInSight) {
	const std::vector<geometry::OccluderSegment> walls = {
		{metres(-20.0, 0.0), metres(-0.5, 0.0)},
		{metres(0.5, 0.0), metres(20.0, 0.0)},
		{metres(-0.5, 0.0), metres(-0.5, 0.2)},
		{metres(0.5, 0.0), metres(0.5, 0.2)},
		{metres(-20.0, 0.2), metres(-0.5, 0.2)},
		{metres(0.5, 0.2), metres(20.0, 0.2)},
		{metres(-20.0, 0.0), metres(-20.0, 0.2)},
		{metres(20.0, 0.0), metres(20.0, 0.2)},
	};
	Walks walks(ground, walls, false);
	walks.walk(1, {metres(-6.0, -4.0), metres(0.0, -3.0), metres(0.0, 6.0)}, 100);
	walks.expectSeen(45.0, kSeenWithinMm);
	EXPECT_GT(walks.seen.sweepsBuilt(), 0U);
	EXPECT_GT(walks.seen.registrations(SeenArea::Origin::Sweep), 0U);
}

// Points strictly between the two looks, kSeenSweepSpacingMm apart, four a tick; none for a look that adds nothing.
TEST_P(RoundSeenArea, ALookThatAddsGroundIsSwept) {
	const std::vector<geometry::OccluderSegment> walls = {{metres(3.0, -10.0), metres(3.0, 10.0)}};
	std::vector<Place>							 builtAt;
	const auto									 lookFrom = [&](const Frame& eye, std::int64_t reach) {
		  return geometry::computeVisibilityPolygon({0, 0}, reach, ground.edgesFrom(eye, walls));
	};
	seen.setSightBuilder([&](const Frame& eye, std::int64_t, const SightRanges& rim, std::span<const construction::OpeningId>) {
		builtAt.push_back(eye.origin());
		return SeenArea::BuiltSight{geometry::starClippedToConvex(lookFrom(eye, kSightMm), {0, 0}, vision::rimOf({0, 0}, rim)), rim};
	});
	const Frame first = ground.eyeAt(metres(-0.5, 0.0));
	const Frame second = ground.eyeAt(metres(0.5, 0.0));
	seen.queueSightPolygon(first, lookFrom(first, kSightMm), {kSightMm, kPlainRim, {}});
	drain(seen);
	EXPECT_EQ(seen.sweepsBuilt(), 0U);
	const SeenArea::Look walked{kSightMm, kPlainRim, {{first.origin()}, kPlainRim}};
	seen.queueSightPolygon(second, lookFrom(second, kSightMm), walked);
	seen.update();
	EXPECT_GT(seen.lastTickWork().sweepPointsBuilt, 0U);
	EXPECT_LE(seen.lastTickWork().sweepPointsBuilt, vision::kSeenSweepPointsPerTick);
	drain(seen);
	ASSERT_EQ(builtAt.size(), 9U);
	for (std::size_t point = 0; point < builtAt.size(); ++point) {
		const Vec2i64 off = ground.frame.toMillimeters(builtAt[point]) - metres(-0.4 + 0.1 * static_cast<double>(point), 0.0);
		EXPECT_LE(std::max(std::abs(off.x), std::abs(off.y)), 1);
	}
	const std::size_t rings = seen.ringsRegistered();
	seen.queueSightPolygon(second, lookFrom(second, kSightMm), walked);
	drain(seen);
	EXPECT_EQ(seen.ringsRegistered(), rings);
	EXPECT_EQ(builtAt.size(), 9U);
}

// What is swept between two looks goes past the doors open at either of them, and the look where he leaves past those of the last.
TEST_P(RoundSeenArea, WhatIsSweptGoesPastTheDoorsOpenOnTheWay) {
	using Doors = std::vector<construction::OpeningId>;
	const std::vector<geometry::OccluderSegment> walls = {{metres(3.0, -10.0), metres(3.0, 10.0)}};
	std::vector<Doors>							 openAtBuilds;
	seen.setSightBuilder([&](const Frame& eye, std::int64_t, const SightRanges& rim, std::span<const construction::OpeningId> openThen) {
		openAtBuilds.emplace_back(openThen.begin(), openThen.end());
		const Ring sight = geometry::computeVisibilityPolygon({0, 0}, kSightMm, ground.edgesFrom(eye, walls));
		return SeenArea::BuiltSight{geometry::starClippedToConvex(sight, {0, 0}, vision::rimOf({0, 0}, rim)), rim};
	});
	vision::globe::SightFeed feed;
	const auto				 look = [&](std::uint64_t revision, const Vec2i64& builtAt, const Vec2i64& at, const Doors& open) {
		  const Frame eye = ground.eyeAt(builtAt);
		  const Ring  inSight = geometry::starClippedToConvex(
			  geometry::computeVisibilityPolygon({0, 0}, kSightMm, ground.edgesFrom(eye, walls)), {0, 0}, vision::rimOf({0, 0}, kPlainRim)
		  );
		  feed.follow(
			  seen,
			  1,
			  ground.eyeAt(at),
			  {.buildRevision = revision,
			   .polygonRevision = revision,
			   .eye = &eye,
			   .sightMm = kSightMm,
			   .ranges = &kPlainRim,
			   .inSight = &inSight,
			   .opaqueWallInReach = true,
			   .openDoors = open},
			  500,
			  400
		  );
	};
	look(1, metres(-0.5, 0.0), metres(-0.5, 0.0), {3, 7});
	look(1, metres(-0.5, 0.0), metres(0.0, 0.0), {3, 7});
	look(2, metres(0.5, 0.0), metres(0.5, 0.0), {7, 9});
	drain(seen);
	EXPECT_FALSE(openAtBuilds.empty());
	EXPECT_EQ(std::ranges::count(openAtBuilds, Doors{3, 7, 9}), std::ssize(openAtBuilds));

	openAtBuilds.clear();
	look(2, metres(0.5, 0.0), metres(0.8, 0.0), {7, 9});
	feed.leave(seen, 1);
	ASSERT_FALSE(openAtBuilds.empty());
	EXPECT_EQ(openAtBuilds.front(), (Doors{7, 9}));
}

// A full queue thins each run between its ends, and drops the oldest whole when that gives nothing.
TEST_P(RoundSeenArea, AFullSweepQueueThinsEachRunKeepingItsEnds) {
	std::vector<double> builtAt;
	seen.setSightBuilder([&](const Frame& eye, std::int64_t, const SightRanges& rim, std::span<const construction::OpeningId>) {
		builtAt.push_back(static_cast<double>(ground.frame.toMillimeters(eye.origin()).x));
		return SeenArea::BuiltSight{vision::rimOf({0, 0}, rim), rim};
	});
	// Ten runs of 39 points, each on ground of its own.
	for (int run = 0; run < 10; ++run) {
		const Frame from = ground.eyeAt(metres(200.0 * run - 900.0, 0.0));
		const Frame to = ground.eyeAt(metres(200.0 * run - 896.0, 0.0));
		seen.queueSightPolygon(to, vision::rimOf({0, 0}, kPlainRim), {kSightMm, kPlainRim, {{from.origin()}, kPlainRim}});
	}
	std::size_t mostWaiting = 0;
	for (int tick = 0; tick < 2'000 && (seen.shapesPending() > 0 || seen.sweepsWaiting() > 0); ++tick) {
		seen.update();
		mostWaiting = std::max(mostWaiting, seen.sweepsWaiting());
	}
	EXPECT_LE(mostWaiting, vision::kSeenSweepPointsMost);
	EXPECT_GT(seen.sweepPointsDropped(), 0U);
	EXPECT_EQ(seen.sweepRunsDroppedWhole(), 0U);
	for (int run = 0; run < 10; ++run) {
		for (const double end : {-899.9, -896.1}) {
			EXPECT_TRUE(std::ranges::any_of(builtAt, [&](double x) { return std::abs(x - (200.0 * run + end) * 1000.0) <= 5.0; })) << run;
		}
	}

	// More runs than there is room for the ends of. What they would see is no matter here.
	seen.setSightBuilder([](const Frame&, std::int64_t, const SightRanges&, std::span<const construction::OpeningId>) {
		return SeenArea::BuiltSight{};
	});
	constexpr std::int64_t kShortSightMm = 3'000;
	const SightRanges	   shortRim = vision::equalRanges(kShortSightMm);
	for (int run = 0; run < 200; ++run) {
		const Frame from = ground.eyeAt(metres(10.0 * run - 1000.0, 100.0));
		const Frame to = ground.eyeAt(metres(10.0 * run - 999.2, 100.0));
		seen.queueSightPolygon(to, square(0.0, 0.0, 2.0), {kShortSightMm, shortRim, {{from.origin()}, shortRim}});
	}
	mostWaiting = 0;
	for (int tick = 0; tick < 2'000 && seen.shapesPending() > 0; ++tick) {
		seen.update();
		mostWaiting = std::max(mostWaiting, seen.sweepsWaiting());
	}
	EXPECT_LE(mostWaiting, vision::kSeenSweepPointsMost);
	EXPECT_GT(seen.sweepRunsDroppedWhole(), 0U);
}

// A jump is not walked: nothing between is seen, and the leg before it ends.
TEST_P(RoundSeenArea, AJumpLeavesTheGroundBetweenUnseen) {
	vision::globe::SightFeed feed;
	const auto				 stand = [&](const Vec2i64& at, std::uint64_t revision) {
		  const Frame eye = ground.eyeAt(at);
		  feed.follow(seen, 1, eye, {.buildRevision = revision, .eye = &eye, .sightMm = kSightMm, .ranges = &kPlainRim}, 500, 400);
		  seen.update();
	};
	stand({0, 0}, 1);
	stand(metres(200.0, 0.0), 2);
	EXPECT_EQ(feed.legsEndedBy(vision::LegEnd::Jump), 1U);
	EXPECT_FALSE(isSeen(metres(100.0, 0.0)));
	EXPECT_TRUE(isSeen({0, 0}));
	EXPECT_TRUE(isSeen(metres(200.0, 0.0)));
	// To the far side of the planet, which no frame reaches.
	const Place farPlace(-ground.frame.origin().x, -ground.frame.origin().y, -ground.frame.origin().z);
	const Frame far(ground.planet, farPlace);
	feed.follow(seen, 1, far, {.buildRevision = 3, .eye = &far, .sightMm = kSightMm, .ranges = &kPlainRim}, 500, 400);
	EXPECT_EQ(feed.legsEndedBy(vision::LegEnd::Jump), 2U);
	feed.leave(seen, 1);
	drain(seen);
	EXPECT_TRUE(seen.isSeen(farPlace));
}

// Into a wood, by a jump or in one long step: what is still drawn round him from the open is seen where he comes to.
TEST_P(RoundSeenArea, WhatIsDrawnRoundHimIsSeenWhereSightDropsAtOnce) {
	const SightRanges inWood = vision::equalRanges(20'000);
	for (const auto& [stepMetres, reason] : {std::pair{100.0, vision::LegEnd::Jump}, {1.5, vision::LegEnd::Spread}}) {
		SeenArea				 area(ground.planet);
		vision::globe::SightFeed feed;
		const Frame				 open = ground.eyeAt(metres(-0.5, 0.3));
		const Frame				 wood = ground.eyeAt(metres(-0.5 + stepMetres, 0.3));
		feed.follow(area, 1, open, {.buildRevision = 1, .eye = &open, .sightMm = kSightMm, .ranges = &kPlainRim}, 500, 400);
		feed.follow(area, 1, wood, {.buildRevision = 2, .eye = &wood, .sightMm = kSightMm, .ranges = &inWood}, 500, 400);
		EXPECT_EQ(feed.legsEndedBy(reason), 1U);
		area.update();
		expectDrawnIsSeen(area, feed, wood, wood);
	}
}

// Vision's builds lag behind him, so where he comes to rest, and where he leaves, he looks for himself, with the rim of the build
// before turned to the ground there. His way there is swept, its turn too, only with a wall near.
TEST_P(RoundSeenArea, HeLooksWhereHeRestsAndWhereHeLeaves) {
	for (const bool isWallNear : {false, true}) {
		SCOPED_TRACE(isWallNear);
		SeenArea				 area(ground.planet);
		vision::globe::SightFeed feed;
		std::vector<Place>		 builtAt;
		area.setSightBuilder([&](const Frame& eye, std::int64_t, const SightRanges& rim, std::span<const construction::OpeningId>) {
			builtAt.push_back(eye.origin());
			const Ring	  shape = vision::rimOf({0, 0}, rim);
			const Vec2i64 here = ground.frame.toMillimeters(eye.origin());
			const auto	  isInRim = [&](const Vec2i64& way) {
				   return geometry::pointInPolygon(eye.toMillimeters(ground.at(here + way)), shape) != PointInPolygon::Outside;
			};
			EXPECT_FALSE(isInRim(metres(27.0, 0.0))) << here.x << ", " << here.y;
			EXPECT_TRUE(isInRim(metres(-27.0, 0.0))) << here.x << ", " << here.y;
			return SeenArea::BuiltSight{shape, rim};
		});
		const auto isBuiltAt = [&](const Vec2i64& point) {
			return std::ranges::any_of(builtAt, [&](const Place& place) {
				const Vec2i64 off = ground.frame.toMillimeters(place) - point;
				return std::max(std::abs(off.x), std::abs(off.y)) <= 2;
			});
		};
		const Vec2i64	  start = metres(-0.7, -0.3);
		const Vec2i64	  turn = metres(-0.7, 0.3);
		const Vec2i64	  rest = metres(0.7, 0.3);
		const Vec2i64	  end = metres(0.7, 0.6);
		const Frame		  eye = ground.eyeAt(start);
		const SightRanges ranges = thinnedToward(eastFrom(ground, eye));
		const Ring		  inSight = vision::rimOf({0, 0}, ranges);
		const auto		  walk = [&](const Vec2i64& from, const Vec2i64& to) {
			   const Vec2i64	  way = to - from;
			   const std::int64_t steps = (std::abs(way.x) + std::abs(way.y)) / 100;
			   for (std::int64_t step = 1; step <= steps; ++step) {
				   feed.follow(
					   area,
					   1,
					   ground.eyeAt(from + Vec2i64{way.x * step / steps, way.y * step / steps}),
					   {.buildRevision = 1,
							.polygonRevision = 1,
							.eye = &eye,
							.sightMm = kSightMm,
							.ranges = &ranges,
							.inSight = &inSight,
							.opaqueWallInReach = isWallNear},
					   500,
					   400
				   );
			   }
		};
		const auto stand = [&](const Vec2i64& at) {
			walk(at - Vec2i64{0, 100}, at);
		};
		stand(start);
		walk(start, turn);
		walk(turn, rest);
		drain(area);
		EXPECT_TRUE(builtAt.empty());
		stand(rest);
		stand(rest);
		EXPECT_EQ(builtAt.size(), 1U);
		EXPECT_TRUE(isBuiltAt(rest));
		drain(area);
		EXPECT_EQ(isBuiltAt(turn), isWallNear);
		walk(rest, end);
		EXPECT_FALSE(isBuiltAt(end));
		feed.leave(area, 1);
		EXPECT_TRUE(isBuiltAt(end));
		drain(area);
		EXPECT_EQ(area.sweepsBuilt() > 0, isWallNear);
	}
}

// The same beside a wall: neither his leg nor the look from before runs on to where he lands, and nothing is swept between.
TEST_P(RoundSeenArea, AJumpBesideAWallLeavesTheGroundBetweenUnseen) {
	const Ring look = vision::rimOf({0, 0}, kPlainRim);
	seen.setSightBuilder([&](const Frame&, std::int64_t, const SightRanges& rim, std::span<const construction::OpeningId>) {
		return SeenArea::BuiltSight{vision::rimOf({0, 0}, rim), rim};
	});
	vision::globe::SightFeed feed;
	std::uint64_t			 revision = 0;
	const auto				 stand = [&](const Vec2i64& at, bool isByAWall) {
		  const Frame eye = ground.eyeAt(at);
		  ++revision;
		  feed.follow(
			  seen,
			  1,
			  eye,
			  {.buildRevision = revision,
						   .polygonRevision = revision,
						   .eye = &eye,
						   .sightMm = kSightMm,
						   .ranges = &kPlainRim,
						   .inSight = isByAWall ? &look : nullptr,
						   .opaqueWallInReach = isByAWall},
			  500,
			  400
		  );
		  for (int tick = 0; tick < 30; ++tick) {
			  seen.update();
		  }
	};
	stand({0, 0}, false);
	for (const auto& [x, isByAWall] : {std::pair{200.0, true}, {400.0, true}, {600.0, false}, {800.0, false}}) {
		stand(metres(x, 0.0), isByAWall);
		EXPECT_TRUE(isSeen(metres(x, 0.0)));
		EXPECT_FALSE(isSeen(metres(x - 100.0, 0.0))) << x;
	}
	EXPECT_EQ(seen.sweepsBuilt(), 0U);
}
