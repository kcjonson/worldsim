#include "PatchableMesh.h"
#include "PathQuery.h"
#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>
#include <unordered_set>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	using Meters = glm::dvec2;

	std::vector<Place> placesOf(const Frame& frame, const std::vector<Meters>& corners) {
		std::vector<Place> places;
		for (const Meters& corner : corners) {
			places.push_back(frame.toPlace(corner));
		}
		return places;
	}

	std::vector<Meters> box(double left, double top, double right, double bottom) {
		return {{left, top}, {right, top}, {right, bottom}, {left, bottom}};
	}

	Frame frameAt(const Planet& planet, const Spot& spot) {
		return {planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude)};
	}

} // namespace

TEST(GlobeMeshReads, DoorsAndWhatOpens) {
	const Planet planet(kEarthRadiusMillimeters);
	for (const Spot& spot : kSpots) {
		const Frame	  frame = frameAt(planet, spot);
		PatchableMesh mesh(planet);
		// Two rooms with a wall between, and a doorway in the wall filled by the door's own outline.
		NavOutline frontDoor{.ring = placesOf(frame, box(-0.5, -0.1, 0.5, 0.1)), .blocked = true, .provenanceId = 10, .openingId = 7};
		EXPECT_TRUE(mesh.applyPatch({.adds = {{.ring = placesOf(frame, box(-4, -4, 4, 4)), .provenanceId = 1}}}).opens);
		mesh.applyPatch({
			.adds =
				{{.ring = placesOf(frame, box(-5, -0.1, -0.5, 0.1)), .blocked = true, .provenanceId = 10},
				 {.ring = placesOf(frame, box(0.5, -0.1, 5, 0.1)), .blocked = true, .provenanceId = 10}},
		});
		const nav::RingId filled = mesh.applyPatch({.adds = {frontDoor}}).added.front();
		mesh.refreshWidths();
		ASSERT_EQ(mesh.validate(), "");

		const Place								south = frame.toPlace(Meters{0.3, 3});
		const Place								north = frame.toPlace(Meters{-0.4, -3});
		const std::unordered_set<std::uint64_t> wall{10};
		const std::unordered_set<std::uint64_t> door{7};
		const std::unordered_set<std::uint64_t> none;
		EXPECT_TRUE(pathThrough(mesh.view(), south, north, 300).reachable);
		EXPECT_TRUE(pathThrough(mesh.view(), south, north, 300, {&wall, &door}).reachable);
		EXPECT_FALSE(pathThrough(mesh.view(), south, north, 300, {&wall, &none}).reachable);

		// The doorway's own width, and the end of it.
		const std::uint64_t before = mesh.epoch();
		const std::uint64_t opened = mesh.components().epoch();
		const PatchReport	added =
			mesh.applyPatch({.doorAdds = {{7, frame.toPlace(Meters{-0.5, 0.1}), frame.toPlace(Meters{0.5, 0.1}), 400}}});
		EXPECT_FALSE(added.changes.empty());
		for (const nav::ChangedTriangle& change : added.changes) {
			EXPECT_EQ(std::ranges::count(mesh.triangles()[change.id].edgeOpening, 7), 1);
			EXPECT_GE(
				std::ranges::count_if(
					mesh.triangles()[change.id].v,
					[&](std::uint32_t corner) {
						return added.changedGround.front().meets(boxAt(planet, directionOf(mesh.vertices()[corner])));
					}
				),
				2
			);
		}
		ASSERT_EQ(added.changedGround.size(), 1);
		EXPECT_NE(mesh.epoch(), before);
		EXPECT_NE(mesh.components().epoch(), opened);
		ASSERT_EQ(mesh.validate(), "");
		EXPECT_FALSE(pathThrough(mesh.view(), south, north, 300, {&wall, &door}).reachable);
		EXPECT_TRUE(pathThrough(mesh.view(), south, north, 199, {&wall, &door}).reachable);
		// It stays through a patch that makes the triangles there again.
		EXPECT_FALSE(mesh.applyPatch({.adds = {{.ring = placesOf(frame, box(-0.1, 1.0, 0.1, 1.05)), .blocked = true, .provenanceId = -3}}}
		).opens);
		mesh.refreshWidths();
		ASSERT_EQ(mesh.validate(), "");
		EXPECT_FALSE(pathThrough(mesh.view(), south, north, 300, {&wall, &door}).reachable);
		// Whoever was too wide for it may get through now.
		const std::uint64_t shut = mesh.components().epoch();
		mesh.applyPatch({.doorRemoves = added.doorsAdded});
		EXPECT_NE(mesh.components().epoch(), shut);
		ASSERT_EQ(mesh.validate(), "");
		EXPECT_TRUE(pathThrough(mesh.view(), south, north, 300, {&wall, &door}).reachable);
		EXPECT_TRUE(mesh.applyPatch({.removes = {filled}}).opens);
	}
}

// A stone put into a wall is what's nearest a stake behind another, 20 m long. The way from one to the other crosses the
// long wall in its middle, where neither end of the edges it crosses is anywhere near.
TEST(GlobeMeshReads, WidthsAcrossTheMiddleOfALongWall) {
	const Planet  planet(kEarthRadiusMillimeters);
	const Frame	  frame = frameAt(planet, {60.0, 40.0});
	PatchableMesh mesh(planet);
	const auto	  blocked = [&](const std::vector<Meters>& corners, std::int64_t name) {
		   return NavOutline{.ring = placesOf(frame, corners), .blocked = true, .provenanceId = name};
	};
	mesh.applyPatch({
		.adds =
			{
				{.ring = placesOf(frame, box(-15, -10, 15, 10)), .provenanceId = 1},
				blocked(box(-10, -0.1, 10, 0.1), 10),
				blocked({{0, -0.3}, {-1, -1.3}, {1, -1.3}}, 11),
				blocked({{0, 1}, {0.3, 1.5}, {-0.3, 1.5}}, -3),
			},
	});
	mesh.refreshWidths();
	mesh.applyPatch({.adds = {blocked(box(-0.1, -0.8, 0.1, -0.6), -4)}});
	mesh.refreshWidths();
	EXPECT_EQ(mesh.validate(), "");
}

TEST(GlobeMeshReads, GroupsOfBlockers) {
	const Planet	   planet(kEarthRadiusMillimeters);
	const Frame		   frame = frameAt(planet, kSpots[7]);
	const std::int64_t tag = nav::kBlockerGroupTagBase + 4;
	PatchableMesh	   mesh(planet);
	NavOutline		   shared{.ring = placesOf(frame, box(-1, -1, 1, 1)), .blocked = true, .provenanceId = tag};
	shared.blockerGroup = {10, 20};
	const nav::RingId ring = mesh.applyPatch({.adds = {{.ring = placesOf(frame, box(-4, -4, 4, 4)), .provenanceId = 1}, shared}}).added[1];
	ASSERT_NE(mesh.blockerGroup(tag), nullptr);
	EXPECT_EQ(*mesh.blockerGroup(tag), shared.blockerGroup);
	mesh.applyPatch({.removes = {ring}});
	EXPECT_EQ(mesh.blockerGroup(tag), nullptr);
	EXPECT_EQ(mesh.validate(), "");
}

// Shapes against ground with a pond-shaped hole in it, by flat maths on how they were drawn.
TEST(GlobeMeshReads, CoverAndEdges) {
	std::mt19937_64			  random(6);
	const std::vector<Planet> all = planets();
	int						  covered = 0;
	int						  bare = 0;
	for (std::size_t at = 0; at < kSpots.size(); ++at) {
		const Planet& planet = all[at % all.size()];
		const Frame	  frame = frameAt(planet, kSpots[at]);
		PatchableMesh mesh(planet);
		// Four strips round a square with nothing in it, three metres to a side; they share their borders.
		mesh.applyPatch({
			.adds =
				{{.ring = placesOf(frame, {{-9, -9}, {9, -9}, {9, -1.5}, {1.5, -1.5}, {-1.5, -1.5}, {-9, -1.5}}), .provenanceId = 1},
				 {.ring = placesOf(frame, {{-9, 1.5}, {-1.5, 1.5}, {1.5, 1.5}, {9, 1.5}, {9, 9}, {-9, 9}}), .provenanceId = 1},
				 {.ring = placesOf(frame, box(-9, -1.5, -1.5, 1.5)), .provenanceId = 1},
				 {.ring = placesOf(frame, box(1.5, -1.5, 9, 1.5)), .provenanceId = 1}},
		});
		ASSERT_EQ(mesh.validate(), "");
		for (int count = 0; count < 150; ++count) {
			const Meters middle{between(random, -9, 9), between(random, -9, 9)};
			const Meters half{between(random, 0.05, 2.5), between(random, 0.05, 2.5)};
			const auto	 outer = std::max(std::abs(middle.x) + half.x, std::abs(middle.y) + half.y) - 9.0;
			// How far it reaches into the hole.
			const double inner = std::min(1.5 + half.x - std::abs(middle.x), 1.5 + half.y - std::abs(middle.y));
			const double over = std::max(outer, inner);
			const bool	 covers =
				mesh.groundCovers(placesOf(frame, box(middle.x - half.x, middle.y - half.y, middle.x + half.x, middle.y + half.y)));
			if (over < -0.003) {
				ASSERT_TRUE(covers) << middle.x << " " << middle.y << " " << half.x << " " << half.y;
				++covered;
			} else if (over > 0.012) {
				ASSERT_FALSE(covers) << middle.x << " " << middle.y << " " << half.x << " " << half.y;
				++bare;
			}
		}
		// A sliver under the slack may be missing, and one drawn just like the ground is ground.
		EXPECT_TRUE(mesh.groundCovers(placesOf(frame, box(-9, 1.5, 9, 9))));
		EXPECT_TRUE(mesh.groundCovers(placesOf(frame, box(-9.001, 1.499, 9.001, 9.001))));
		EXPECT_FALSE(mesh.groundCovers(placesOf(frame, box(20, 20, 21, 21))));

		// All of the edge, ground on its left: round the outside one way and round the hole the other. Not the shared borders.
		double outside = 0.0;
		double hole = 0.0;
		for (const Segment& edge : mesh.meshEdgesNear(boxRound(planet, placesOf(frame, box(-10, -10, 10, 10))))) {
			const Meters from = frame.toMeters(edge.start);
			const Meters way = frame.toMeters(edge.end) - from;
			const Meters middle = from + way * 0.5;
			const double turn = middle.x * way.y - middle.y * way.x; // y runs south, so counter-clockwise is less than nothing
			(glm::length(middle) > 5.0 ? outside : hole) += turn / 2.0;
		}
		EXPECT_NEAR(outside, -18.0 * 18.0, 0.1);
		EXPECT_NEAR(hole, 3.0 * 3.0, 0.1);
	}
	EXPECT_GT(covered, 200);
	EXPECT_GT(bare, 200);
}
