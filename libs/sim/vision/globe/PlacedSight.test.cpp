#include "PlacedSight.h"

#include "LaidGround.test.h"

#include <visibility/ForestShape.h>
#include <visibility/Visibility.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <random>
#include <string>
#include <utility>
#include <vector>

using geometry::Ring;
using geometry::Vec2i64;
using geometry::globe::Frame;
using vision::BodyKind;
using vision::globe::PlacedRing;
using vision::globe::PlacedSight;
using vision::globe::RingInReach;
using vision::globe::testing::kSpots;
using vision::globe::testing::LaidGround;
using vision::globe::testing::Spot;

namespace {

	Ring rectangle(Vec2i64 low, Vec2i64 high) {
		return {low, {high.x, low.y}, high, {low.x, high.y}};
	}

	const Ring kSquare = rectangle({-200, -200}, {200, 200});
	const Ring kChevron = {{0, 0}, {300, 300}, {0, 100}, {-300, 300}};

	class RoundPlacedSight : public ::testing::TestWithParam<Spot> {
	  protected:
		PlacedSight::Key keyAt(const Vec2i64& at, std::int64_t kind = 1) const { return {ground.at(at), kind}; }

		// An outline round a spot, in the frame at the spot, which is turned from the ground's beside the pole.
		Ring outlineAt(const Vec2i64& at, const Ring& outline) const {
			Ring there;
			for (const Vec2i64& corner : outline) {
				there.push_back(corner + at);
			}
			return ground.ringFrom(ground.eyeAt(at), there);
		}

		std::vector<RingInReach> within(const Vec2i64& at, std::int64_t radiusMm) const {
			std::vector<RingInReach> found;
			placed.within(ground.eyeAt(at), radiusMm, found);
			return found;
		}
		const PlacedRing& nearestTo(const Vec2i64& at, std::int64_t radiusMm) const { return placed.ring(within(at, radiusMm).front().slot); }

		LaidGround					 ground{GetParam()};
		geometry::globe::SightBodies bodies{ground.planet};
		PlacedSight					 placed{ground.planet, bodies};
	};

} // namespace

TEST_P(RoundPlacedSight, MeasuresFindsAndForgets) {
	const std::vector<Ring> clockwise = {{kSquare.rbegin(), kSquare.rend()}};
	placed.add(keyAt({0, 0}), clockwise, "Bush", 5'000);
	placed.add(keyAt({50'000, 0}), std::vector<Ring>{rectangle({-500, -500}, {500, 500})}, "Boulder", 6'000);
	EXPECT_EQ(placed.size(), 2U);

	// 800 mm from the edge's nearest point.
	EXPECT_EQ(within({1'000, 0}, 802).size(), 1U);
	EXPECT_TRUE(within({1'000, 0}, 798).empty());
	EXPECT_TRUE(within({1'000, 0}, -1).empty());
	const RingInReach found = within({1'000, 0}, 802).front();
	const PlacedRing  bush = placed.ring(found.slot);
	EXPECT_EQ(bush.perimeterMm, 1'600);
	EXPECT_EQ(bush.diameterMm, 565);
	EXPECT_EQ(bush.kind, BodyKind::Soft);
	EXPECT_EQ(bush.arrivedMs, 5'000);
	EXPECT_EQ(placed.shape(found.slot).defName, "Bush");

	const Frame				eye = ground.eyeAt({1'000, 0});
	const vision::SightBody body = placed.sightBody(found, eye, 77);
	EXPECT_EQ(body.id, bush.serial);
	EXPECT_EQ(body.arrival, 77);
	EXPECT_EQ(body.centre, eye.toMillimeters(bush.centre));
	EXPECT_EQ(body.edges.size(), 4U);
	EXPECT_TRUE(body.faces.empty());
	geometry::Int128 doubled(0);
	for (std::size_t edge = 0; edge < body.edges.size(); ++edge) {
		doubled = doubled + geometry::cross(body.edges[edge].a, body.edges[edge].b);
		EXPECT_EQ(body.edges[body.previousEdge[edge]].b, body.edges[edge].a);
	}
	EXPECT_GT(doubled.sign(), 0) << "the solid is on the left";

	const std::vector<RingInReach> boulder = within({50'000, 1'000}, 1'000);
	ASSERT_EQ(boulder.size(), 1U);
	EXPECT_EQ(placed.ring(boulder.front().slot).kind, BodyKind::Opaque);
	EXPECT_EQ(placed.sightBody(boulder.front(), ground.eyeAt({50'000, 1'000}), 0).faces.size(), 4U);
	EXPECT_TRUE(bodies.insideSolid(ground.at({50'000, 0})));
	EXPECT_FALSE(bodies.insideSolid(ground.at({0, 0})));

	placed.add(keyAt({0, 0}), std::vector<Ring>{kSquare}, "Bush", 9'000);
	EXPECT_EQ(placed.size(), 2U);
	EXPECT_GT(within({0, 0}, 1'000).front().serial, bush.serial) << "one put in again is another";
	placed.remove(keyAt({50'000, 0}));
	placed.remove(keyAt({70'000, 0}));
	EXPECT_EQ(placed.size(), 1U);
	EXPECT_FALSE(bodies.insideSolid(ground.at({50'000, 0})));
	placed.add(keyAt({0, 0}), std::vector<Ring>{Ring{{0, 0}, {100, 0}}}, "Line", 0);
	EXPECT_EQ(placed.size(), 0U);
}

TEST_P(RoundPlacedSight, KindIsTheWholeBodysAndFollowsTheLeastSize) {
	placed.add(keyAt({0, 0}), std::vector<Ring>{kChevron}, "Chevron", 0);
	EXPECT_EQ(nearestTo({0, 0}, 2'000).kind, BodyKind::Opaque) << "concave";
	// Small ones far enough apart are opaque together.
	placed.add(keyAt({10'000, 0}), std::vector<Ring>{rectangle({-900, -100}, {-700, 100}), rectangle({700, -100}, {900, 100})}, "Pair", 0);
	for (const RingInReach& part : within({10'000, 0}, 2'000)) {
		EXPECT_EQ(placed.ring(part.slot).kind, BodyKind::Opaque);
		EXPECT_EQ(placed.ring(part.slot).diameterMm, 282);
	}
	const auto inPair = ground.eyeAt({10'000, 0}).toPlace(Vec2i64{800, 0});
	placed.add(keyAt({20'000, 0}), std::vector<Ring>{kSquare}, "Bush", 0);
	const Vec2i64 inBush{20'000, 0};
	EXPECT_FALSE(bodies.insideSolid(ground.at(inBush)));
	EXPECT_TRUE(bodies.insideSolid(inPair));
	placed.setOpaqueLeastDiameterMm(500);
	EXPECT_EQ(nearestTo(inBush, 500).kind, BodyKind::Opaque);
	EXPECT_TRUE(bodies.insideSolid(ground.at(inBush)));
	placed.setOpaqueLeastDiameterMm(5'000);
	EXPECT_FALSE(bodies.insideSolid(ground.at(inBush)));
	EXPECT_FALSE(bodies.insideSolid(inPair));
	EXPECT_EQ(nearestTo({0, 0}, 2'000).kind, BodyKind::Opaque) << "concave still";
}

// A wood of trunks and boulders, asked from many spots: those the plain sum over every outline finds, in the order they came,
// and the range the forest leaves on each side what it would be from their flat measures, within what a millimetre moves it.
TEST_P(RoundPlacedSight, AWoodIsWhatItsOutlinesSay) {
	struct Tree {
		Ring	outline; // on the ground laid flat
		Vec2i64 centre;
		double	perimeterMm = 0.0;
	};
	std::vector<Tree> trees;
	std::mt19937_64	  random(1'723);
	const auto		  between = [&](std::int64_t low, std::int64_t high) {
		   return low + static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(high - low + 1));
	};
	for (std::uint32_t tree = 0; tree < 600; ++tree) {
		const Vec2i64	   at{between(-40'000, 40'000), between(-40'000, 40'000)};
		const std::int64_t half = between(60, 420);
		const Ring		   shape = {{-half, -half / 2}, {half / 3, -half}, {half, half / 2}, {-half / 4, half}};
		Tree&			   planted = trees.emplace_back();
		Vec2i64			   sum{0, 0};
		for (std::size_t corner = 0; corner < shape.size(); ++corner) {
			const Vec2i64 side = shape[(corner + 1) % shape.size()] - shape[corner];
			planted.outline.push_back(shape[corner] + at);
			planted.perimeterMm += std::hypot(static_cast<double>(side.x), static_cast<double>(side.y));
			sum = sum + planted.outline.back();
		}
		planted.centre = {sum.x / 4, sum.y / 4};
		placed.add(keyAt(at, tree), std::vector<Ring>{outlineAt(at, shape)}, "Tree", tree * 10);
	}
	const auto millimetersAway = [](const Tree& tree, const Vec2i64& at) {
		double nearest = 1e300;
		for (std::size_t corner = 0; corner < tree.outline.size(); ++corner) {
			nearest = std::min(nearest, geometry::distanceToSegment(at, tree.outline[corner], tree.outline[(corner + 1) % tree.outline.size()]));
		}
		return nearest;
	};
	const geometry::ForestTunables forest = vision::SightTunables{}.forest();
	std::size_t					   found = 0;
	for (int look = 0; look < 60; ++look) {
		const Vec2i64		at{between(-30'000, 30'000), between(-30'000, 30'000)};
		const std::int64_t radius = between(5'000, 24'000);
		// Within two millimetres of the radius one may be found or not.
		std::vector<std::uint64_t>		  expected;
		std::vector<geometry::ForestBody> flatBodies;
		bool							  onTheEdge = false;
		for (std::size_t tree = 0; tree < trees.size(); ++tree) {
			const double away = millimetersAway(trees[tree], at);
			onTheEdge = onTheEdge || std::abs(away - static_cast<double>(radius)) <= 2.0;
			if (away <= static_cast<double>(radius)) {
				expected.push_back(tree + 1);
				flatBodies.push_back(
					{trees[tree].centre - at, geometry::forestWidthFactor(std::llround(trees[tree].perimeterMm), forest), geometry::kFractionOne}
				);
			}
		}
		if (onTheEdge) {
			continue;
		}
		const std::vector<RingInReach> near = within(at, radius);
		std::vector<std::uint64_t>	   serials;
		std::ranges::transform(near, std::back_inserter(serials), &RingInReach::serial);
		ASSERT_EQ(serials, expected);
		found += near.size();

		const Frame						  eye = ground.eyeAt(at);
		std::vector<geometry::ForestBody> roundBodies;
		for (const RingInReach& tree : near) {
			geometry::ForestBody body = placed.forestBody(tree, geometry::kFractionOne, forest);
			// In the ground's own directions, which over the pole aren't the eye's.
			body.centre = ground.backFrom(eye, body.centre) - at;
			roundBodies.push_back(body);
		}
		const auto depthOf = [&](const std::vector<geometry::ForestBody>& bodies) {
			return geometry::forestLimitedDepth(geometry::forestRawDepth({0, 0}, 20'000, bodies, forest), 20'000, forest);
		};
		const auto flatDepth = depthOf(flatBodies);
		const auto roundDepth = depthOf(roundBodies);
		for (std::size_t side = 0; side < flatDepth.size(); ++side) {
			EXPECT_LE(std::abs(flatDepth[side] - roundDepth[side]), 200) << "side " << side;
		}
	}
	EXPECT_GT(found, 2'000U);
}

// Whoever was built with a soft ring in reach has its outline after it is gone, though another stands in its place.
TEST_P(RoundPlacedSight, ASoftRingGoneKeepsItsOutlineUntilItIsForgotten) {
	const Vec2i64 at{3'000, -1'000};
	placed.add(keyAt(at), std::vector<Ring>{kSquare}, "Bush", 0);
	const Frame				eye = ground.eyeAt({0, 0});
	const RingInReach		found = within({0, 0}, 5'000).front();
	const vision::SoftRing	soft{.serial = found.serial, .slot = found.slot, .centre = found.centre, .diameterMm = 565, .arrival = 77};
	const vision::SightBody expected = placed.sightBody(found, eye, 77);
	const auto				expectOutline = [&](const char* when) {
		 SCOPED_TRACE(when);
		 // Lent by an opaque body that had more of everything.
		 vision::SightBody out{.kind = BodyKind::Opaque, .edges = std::vector<geometry::OccluderSegment>(9), .faces = std::vector<vision::Face>(3)};
		 placed.outlineOf(soft, eye, out);
		 EXPECT_EQ(out.kind, BodyKind::Soft);
		 EXPECT_EQ(out.id, found.serial);
		 EXPECT_EQ(out.centre, expected.centre);
		 EXPECT_EQ(out.diameterMm, 565);
		 EXPECT_EQ(out.arrival, 77);
		 EXPECT_EQ(out.defName, "Bush");
		 EXPECT_TRUE(out.faces.empty());
		 EXPECT_EQ(out.previousEdge, expected.previousEdge);
		 ASSERT_EQ(out.edges.size(), expected.edges.size());
		 for (std::size_t edge = 0; edge < out.edges.size(); ++edge) {
			 EXPECT_EQ(out.edges[edge].a, expected.edges[edge].a);
			 EXPECT_EQ(out.edges[edge].b, expected.edges[edge].b);
		 }
	};
	expectOutline("standing");
	const std::uint64_t before = placed.version();
	placed.remove(keyAt(at));
	expectOutline("gone");
	placed.add(keyAt({4'000, 0}), std::vector<Ring>{rectangle({-100, -300}, {100, 300})}, "Sapling", 0);
	ASSERT_EQ(within({0, 0}, 9'000).front().slot, found.slot);
	expectOutline("another in its place");
	placed.forgetGone(before);
	expectOutline("somebody hasn't looked since");
}

// So has whoever was built with it while it was soft, though it had turned opaque when it went.
TEST_P(RoundPlacedSight, ASoftRingTurnedOpaqueKeepsItsOutlineOnceGone) {
	const Vec2i64 at{3'000, -1'000};
	placed.add(keyAt(at), std::vector<Ring>{kSquare}, "Bush", 0);
	const Frame			   eye = ground.eyeAt({0, 0});
	const RingInReach	   found = within({0, 0}, 5'000).front();
	const vision::SoftRing soft{.serial = found.serial, .slot = found.slot, .centre = found.centre, .diameterMm = 565, .arrival = 77};
	const std::size_t	   edges = placed.sightBody(found, eye, 77).edges.size();
	ASSERT_EQ(placed.ring(found.slot).kind, BodyKind::Soft);
	placed.setOpaqueLeastDiameterMm(500);
	ASSERT_EQ(placed.ring(found.slot).kind, BodyKind::Opaque);
	placed.remove(keyAt(at));
	vision::SightBody out;
	placed.outlineOf(soft, eye, out);
	EXPECT_EQ(out.defName, "Bush");
	EXPECT_EQ(out.edges.size(), edges);
}

INSTANTIATE_TEST_SUITE_P(Spots, RoundPlacedSight, ::testing::ValuesIn(kSpots), [](const auto& spot) {
	return std::string(spot.param.name);
});
