#include "FlatNavMesh.h"
#include "../core/Vec2i64.h"
#include "../predicates/Predicates.h"
#include "LimitPolygon.h"
#include "PathLayouts.test.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>
#include <gtest/gtest.h>

using namespace geometry;
using namespace geometry::nav;
using namespace geometry::nav::testing;

namespace {

	// True if segment [a,b] properly crosses or touches any edge of `ring`.
	bool segmentHitsRing(const Vec2i64& a, const Vec2i64& b, const std::vector<Vec2i64>& ring) {
		const std::size_t n = ring.size();
		for (std::size_t i = 0; i < n; ++i) {
			const Vec2i64&		 r0 = ring[i];
			const Vec2i64&		 r1 = ring[(i + 1) % n];
			SegmentIntersection	 si = intersectSegments(a, b, r0, r1);
			if (si.relation == SegmentRelation::ProperCrossing || si.relation == SegmentRelation::CollinearOverlap) {
				return true;
			}
		}
		return false;
	}

	bool pathHitsRing(const PathResult& path, const std::vector<Vec2i64>& ring) {
		for (std::size_t i = 0; i + 1 < path.points.size(); ++i) {
			if (segmentHitsRing(path.points[i], path.points[i + 1], ring)) {
				return true;
			}
		}
		return false;
	}

	// Minimum float distance from any path vertex to any edge of `ring`.
	double minVertexDistanceToRing(const PathResult& path, const std::vector<Vec2i64>& ring) {
		double			  best = 1e30;
		const std::size_t n	   = ring.size();
		for (const Vec2i64& p : path.points) {
			for (std::size_t i = 0; i < n; ++i) {
				const double d = distanceToSegment(p, ring[i], ring[(i + 1) % n]);
				if (d < best) {
					best = d;
				}
			}
		}
		return best;
	}

} // namespace

TEST(PathQuery, LocateInsideReturnsContainingTriangle) {
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {1000, 0}, {1000, 1000}, {0, 1000}}));
	NavMesh m = buildNavMesh(in);
	ASSERT_FALSE(m.triangles.empty());

	const Vec2i64 p{500, 500};
	std::int32_t  ti = locateTriangle(m, p);
	ASSERT_GE(ti, 0);

	// The returned triangle actually contains p (no edge sees it as Clockwise).
	const NavTriangle& t = m.triangles[ti];
	EXPECT_NE(orientation(m.vertices[t.v[0]], m.vertices[t.v[1]], p), Orientation::Clockwise);
	EXPECT_NE(orientation(m.vertices[t.v[1]], m.vertices[t.v[2]], p), Orientation::Clockwise);
	EXPECT_NE(orientation(m.vertices[t.v[2]], m.vertices[t.v[0]], p), Orientation::Clockwise);
}

TEST(PathQuery, LocateOutsideReturnsMinusOne) {
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {1000, 0}, {1000, 1000}, {0, 1000}}));
	NavMesh m = buildNavMesh(in);

	EXPECT_EQ(locateTriangle(m, Vec2i64{-50, 500}), -1);
	EXPECT_EQ(locateTriangle(m, Vec2i64{500, 5000}), -1);
}

TEST(PathQuery, LocateDeterministic) {
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {2000, 0}, {2000, 2000}, {0, 2000}}));
	in.polygons.push_back(blocked({{800, 800}, {1200, 800}, {1200, 1200}, {800, 1200}}, 7));
	NavMesh m = buildNavMesh(in);

	const Vec2i64 p{300, 300};
	EXPECT_EQ(locateTriangle(m, p), locateTriangle(m, p));
}

TEST(PathQuery, StraightShotOpenSpace) {
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {2000, 0}, {2000, 2000}, {0, 2000}}));
	NavMesh m = buildNavMesh(in);
	ASSERT_FALSE(m.triangles.empty());

	const Vec2i64 start{200, 200};
	const Vec2i64 goal{1800, 1800};
	PathResult	  path = pathThrough(m, start, goal, 0);

	ASSERT_TRUE(path.reachable);
	ASSERT_GE(path.points.size(), 2u);
	EXPECT_EQ(path.points.front(), start);
	EXPECT_EQ(path.points.back(), goal);
	// Open space: the taut path is the straight segment, no intermediate bends.
	EXPECT_EQ(path.points.size(), 2u);
}

TEST(PathQuery, AroundObstacle) {
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {2000, 0}, {2000, 2000}, {0, 2000}}));
	std::vector<Vec2i64> obstacle = {{800, 800}, {1200, 800}, {1200, 1200}, {800, 1200}};
	in.polygons.push_back(blocked(obstacle, 7));
	NavMesh m = buildNavMesh(in);
	ASSERT_FALSE(m.triangles.empty());

	// Start and goal on opposite corners so the straight line passes through the
	// obstacle; the path must bend around it.
	const Vec2i64 start{200, 200};
	const Vec2i64 goal{1800, 1800};
	PathResult	  path = pathThrough(m, start, goal, 0);

	ASSERT_TRUE(path.reachable);
	EXPECT_GT(path.points.size(), 2u) << "path must bend around the obstacle";
	EXPECT_FALSE(pathHitsRing(path, obstacle)) << "no path segment may cross the obstacle";
	EXPECT_EQ(path.points.front(), start);
	EXPECT_EQ(path.points.back(), goal);
}

TEST(PathQuery, ThroughDoor) {
	// Closed room with a doorway gap in the bottom wall [1400,1600] at y=1100.
	// Start outside (below the wall band), goal inside the room.
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {3000, 0}, {3000, 3000}, {0, 3000}}));
	std::vector<Vec2i64> bottomLeft	 = {{1000, 1000}, {1400, 1000}, {1400, 1100}, {1000, 1100}};
	std::vector<Vec2i64> bottomRight = {{1600, 1000}, {2000, 1000}, {2000, 1100}, {1600, 1100}};
	std::vector<Vec2i64> top		 = {{1000, 1900}, {2000, 1900}, {2000, 2000}, {1000, 2000}};
	std::vector<Vec2i64> left		 = {{1000, 1100}, {1100, 1100}, {1100, 1900}, {1000, 1900}};
	std::vector<Vec2i64> right		 = {{1900, 1100}, {2000, 1100}, {2000, 1900}, {1900, 1900}};
	in.polygons.push_back(blocked(bottomLeft, 20));
	in.polygons.push_back(blocked(bottomRight, 24));
	in.polygons.push_back(blocked(top, 21));
	in.polygons.push_back(blocked(left, 22));
	in.polygons.push_back(blocked(right, 23));

	DoorPortal door;
	door.openingId	  = 99;
	door.a			  = {1400, 1100};
	door.b			  = {1600, 1100};
	door.clearWidthMm = 200;
	in.doors.push_back(door);

	NavMesh m = buildNavMesh(in);
	ASSERT_FALSE(m.triangles.empty());

	const Vec2i64 start{1500, 500};	 // below the wall band, in the open exterior
	const Vec2i64 goal{1500, 1500};	 // centre of the room
	PathResult	  path = pathThrough(m, start, goal, 0);

	ASSERT_TRUE(path.reachable) << "doorway must connect exterior to room interior";
	EXPECT_EQ(path.points.front(), start);
	EXPECT_EQ(path.points.back(), goal);

	// The path must not cross any wall block ring (it threads the door gap).
	EXPECT_FALSE(pathHitsRing(path, bottomLeft));
	EXPECT_FALSE(pathHitsRing(path, bottomRight));
	EXPECT_FALSE(pathHitsRing(path, top));
	EXPECT_FALSE(pathHitsRing(path, left));
	EXPECT_FALSE(pathHitsRing(path, right));

	// The route must thread the doorway: some path segment crosses the door gap
	// line between the two opening endpoints (1400,1100)-(1600,1100). A straight
	// shot has no vertex inside the gap, so test segment traversal, not vertices.
	const Vec2i64 doorA{1400, 1100};
	const Vec2i64 doorB{1600, 1100};
	bool		  throughGap = false;
	for (std::size_t i = 0; i + 1 < path.points.size(); ++i) {
		const SegmentRelation rel =
			intersectSegments(path.points[i], path.points[i + 1], doorA, doorB).relation;
		if (rel == SegmentRelation::ProperCrossing || rel == SegmentRelation::EndpointTouch) {
			throughGap = true;
		}
	}
	EXPECT_TRUE(throughGap) << "expected a path segment to cross the doorway gap";
}

TEST(PathQuery, UnreachableClosedRoom) {
	// Closed room, no door: exterior and interior are disconnected.
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {3000, 0}, {3000, 3000}, {0, 3000}}));
	in.polygons.push_back(blocked({{1000, 1000}, {2000, 1000}, {2000, 1100}, {1000, 1100}}, 20));
	in.polygons.push_back(blocked({{1000, 1900}, {2000, 1900}, {2000, 2000}, {1000, 2000}}, 21));
	in.polygons.push_back(blocked({{1000, 1100}, {1100, 1100}, {1100, 1900}, {1000, 1900}}, 22));
	in.polygons.push_back(blocked({{1900, 1100}, {2000, 1100}, {2000, 1900}, {1900, 1900}}, 23));
	NavMesh m = buildNavMesh(in);
	ASSERT_FALSE(m.triangles.empty());

	const Vec2i64 start{500, 500};	 // exterior
	const Vec2i64 goal{1500, 1500};	 // sealed interior
	PathResult	  path = pathThrough(m, start, goal, 0);

	EXPECT_FALSE(path.reachable);
	EXPECT_TRUE(path.points.empty());
}

TEST(PathQuery, OffMesh) {
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {2000, 0}, {2000, 2000}, {0, 2000}}));
	NavMesh m = buildNavMesh(in);

	// Start outside the border.
	EXPECT_FALSE(pathThrough(m, Vec2i64{-100, 500}, Vec2i64{500, 500}, 0).reachable);
	// Goal outside the border.
	EXPECT_FALSE(pathThrough(m, Vec2i64{500, 500}, Vec2i64{9000, 9000}, 0).reachable);
}

TEST(PathQuery, RadiusClearance) {
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}}));
	std::vector<Vec2i64> obstacle = {{1600, 1600}, {2400, 1600}, {2400, 2400}, {1600, 2400}};
	in.polygons.push_back(blocked(obstacle, 7));
	NavMesh m = buildNavMesh(in);
	ASSERT_FALSE(m.triangles.empty());

	const Vec2i64 start{300, 300};
	const Vec2i64 goal{3700, 3700};

	const std::int64_t radius = 200;
	PathResult		   wide	  = pathThrough(m, start, goal, radius);
	PathResult		   zero	  = pathThrough(m, start, goal, 0);
	ASSERT_TRUE(wide.reachable);
	ASSERT_TRUE(zero.reachable);

	// Every vertex of the radius path keeps ~radius clearance from the obstacle
	// (small rounding slack for the mm-rounded corners).
	const double clearance = minVertexDistanceToRing(wide, obstacle);
	EXPECT_GE(clearance, static_cast<double>(radius) - 2.0)
		<< "radius path must keep clearance from the obstacle";

	// A wider radius bows the corner further from the obstacle than radius 0.
	const double clearanceZero = minVertexDistanceToRing(zero, obstacle);
	EXPECT_GT(clearance, clearanceZero) << "wider radius must bow further out";
}

TEST(PathQuery, FunnelTautLShape) {
	// L-shaped corridor around a single reflex corner. A big blocker fills the
	// top-right quadrant; the only route from bottom-right to top-left bends once
	// at the blocker's reflex corner (its bottom-left corner).
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {3000, 0}, {3000, 3000}, {0, 3000}}));
	std::vector<Vec2i64> blocker = {{1000, 1000}, {3000, 1000}, {3000, 3000}, {1000, 3000}};
	in.polygons.push_back(blocked(blocker, 7));
	NavMesh m = buildNavMesh(in);
	ASSERT_FALSE(m.triangles.empty());

	const Vec2i64 start{2500, 500};	 // bottom-right open strip
	const Vec2i64 goal{500, 2500};	 // top-left open strip
	PathResult	  path = pathThrough(m, start, goal, 0);

	ASSERT_TRUE(path.reachable);
	EXPECT_EQ(path.points.size(), 3u) << "L-shape path has one interior bend";
	EXPECT_EQ(path.points.front(), start);
	EXPECT_EQ(path.points.back(), goal);
	// The single interior bend hugs the reflex corner (1000,1000).
	EXPECT_EQ(path.points[1], (Vec2i64{1000, 1000}));
}

TEST(PathQuery, Deterministic) {
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {2000, 0}, {2000, 2000}, {0, 2000}}));
	in.polygons.push_back(blocked({{800, 800}, {1200, 800}, {1200, 1200}, {800, 1200}}, 7));
	NavMesh m = buildNavMesh(in);

	const Vec2i64 start{200, 200};
	const Vec2i64 goal{1800, 1800};
	PathResult	  a = pathThrough(m, start, goal, 0);
	PathResult	  b = pathThrough(m, start, goal, 0);

	ASSERT_EQ(a.reachable, b.reachable);
	ASSERT_EQ(a.points.size(), b.points.size());
	for (std::size_t i = 0; i < a.points.size(); ++i) {
		EXPECT_EQ(a.points[i], b.points[i]);
	}
}

// ---------------------------------------------------------------------------
// Belief filtering: the full footprint is triangulated and tagged, so the same
// truth mesh routes differently per agent (pathfinding-architecture section 5).
// ---------------------------------------------------------------------------

namespace {

	// The wall centre line crossing point (used to assert a path threads the band).
	const Vec2i64 kWallA{0, 100};
	const Vec2i64 kWallB{2000, 100};

	bool crossesWallLine(const PathResult& path) {
		for (std::size_t i = 0; i + 1 < path.points.size(); ++i) {
			const SegmentRelation rel = intersectSegments(path.points[i], path.points[i + 1], kWallA, kWallB).relation;
			if (rel == SegmentRelation::ProperCrossing || rel == SegmentRelation::EndpointTouch) {
				return true;
			}
		}
		return false;
	}

} // namespace

TEST(PathQuery, TruthSealedRoomUnreachable) {
	// A sealed box (no door) is unreachable under truth: the four solid walls block.
	// (Confirms truth still routes as v1: a closed room has no path in.)
	NavMesh m = buildNavMesh(buildBoxRoom(/*withDoor=*/false));
	EXPECT_FALSE(pathThrough(m, kOutside, kInside, 0).reachable);
}

TEST(PathQuery, BeliefEmptyWalksStraightThroughUnseenWall) {
	// Same sealed box, but the agent has seen NOTHING: every wall is absent, so the
	// interior is reachable and the route crosses the north wall line where the wall
	// physically sits. This is the optimistic freespace assumption: plan through the
	// unseen wall.
	NavMesh m = buildNavMesh(buildBoxRoom(/*withDoor=*/false));

	std::unordered_set<std::uint64_t> noSegs;
	std::unordered_set<std::uint64_t> noOps;
	BeliefFilter belief{&noSegs, &noOps};

	PathResult path = pathThrough(m, kOutside, kInside, 0, belief);
	ASSERT_TRUE(path.reachable) << "an unseen wall is absent: the sealed room is reachable in belief";
	EXPECT_EQ(path.points.front(), kOutside);
	EXPECT_EQ(path.points.back(), kInside);
	EXPECT_TRUE(crossesWallLine(path)) << "the path passes through where the (unseen) north wall sits";
}

TEST(PathQuery, BeliefKnowsWallsIsBlocked) {
	// Same sealed box; the agent now knows all four wall segments. No door exists, so
	// every wall blocks: no believed route in, exactly as truth.
	NavMesh m = buildNavMesh(buildBoxRoom(/*withDoor=*/false));

	std::unordered_set<std::uint64_t> segs{
		static_cast<std::uint64_t>(kSegN), static_cast<std::uint64_t>(kSegS),
		static_cast<std::uint64_t>(kSegW), static_cast<std::uint64_t>(kSegE)};
	std::unordered_set<std::uint64_t> noOps;
	BeliefFilter belief{&segs, &noOps};

	PathResult path = pathThrough(m, kOutside, kInside, 0, belief);
	EXPECT_FALSE(path.reachable);
	EXPECT_TRUE(path.points.empty());
}

TEST(PathQuery, BeliefKnowsWallButNotItsDoorIsBlocked) {
	// Box WITH a door in the north wall, but the agent knows the north wall and has
	// not discovered the door: the known wall blocks and the undiscovered door does
	// not help. (Knows all four walls, knows no openings.)
	NavMesh m = buildNavMesh(buildBoxRoom(/*withDoor=*/true));

	std::unordered_set<std::uint64_t> segs{
		static_cast<std::uint64_t>(kSegN), static_cast<std::uint64_t>(kSegS),
		static_cast<std::uint64_t>(kSegW), static_cast<std::uint64_t>(kSegE)};
	std::unordered_set<std::uint64_t> noOps;
	BeliefFilter belief{&segs, &noOps};

	EXPECT_FALSE(pathThrough(m, kOutside, kInside, 0, belief).reachable);
}

TEST(PathQuery, BeliefKnowsWallAndDoorRoutesThroughDoor) {
	// Box WITH a door; the agent knows the walls AND the north door. It routes in
	// through the door span (x in [800,1200]), like a truth query would.
	NavMesh m = buildNavMesh(buildBoxRoom(/*withDoor=*/true));

	std::unordered_set<std::uint64_t> segs{
		static_cast<std::uint64_t>(kSegN), static_cast<std::uint64_t>(kSegS),
		static_cast<std::uint64_t>(kSegW), static_cast<std::uint64_t>(kSegE)};
	std::unordered_set<std::uint64_t> ops{static_cast<std::uint64_t>(kDoorOp)};
	BeliefFilter belief{&segs, &ops};

	PathResult path = pathThrough(m, kOutside, kInside, 0, belief);
	ASSERT_TRUE(path.reachable);
	ASSERT_TRUE(crossesWallLine(path));
	for (std::size_t i = 0; i + 1 < path.points.size(); ++i) {
		SegmentIntersection si = intersectSegments(path.points[i], path.points[i + 1], kWallA, kWallB);
		if (si.relation == SegmentRelation::ProperCrossing) {
			EXPECT_GE(si.point.x, 800);
			EXPECT_LE(si.point.x, 1200) << "known door: must thread the door span, not the solid flank";
		}
	}

	// And a truth query routes the same way (door passes, walls block).
	EXPECT_TRUE(pathThrough(m, kOutside, kInside, 0).reachable);
}

TEST(PathQuery, ADoorClosedToTheMoverIsWall) {
	const NavMesh mesh = buildNavMesh(buildBoxRoom(/*withDoor=*/true));

	const std::unordered_set<std::uint64_t> segs{
		static_cast<std::uint64_t>(kSegN), static_cast<std::uint64_t>(kSegS),
		static_cast<std::uint64_t>(kSegW), static_cast<std::uint64_t>(kSegE)};
	const std::unordered_set<std::uint64_t> ops{static_cast<std::uint64_t>(kDoorOp)};
	const std::unordered_set<std::uint64_t> none;
	const auto listOf = [](std::int64_t opening) {
		return std::make_shared<const std::vector<std::uint64_t>>(std::size_t{1}, static_cast<std::uint64_t>(opening));
	};
	const Vec2i64 inDoorway{1000, 100};

	for (const bool isTruth : {true, false}) {
		SCOPED_TRACE(isTruth ? "truth" : "belief");
		const auto believing = [&](std::shared_ptr<const std::vector<std::uint64_t>> closed) {
			return isTruth ? BeliefFilter{nullptr, nullptr, std::move(closed)} : BeliefFilter{&segs, &ops, std::move(closed)};
		};
		const BeliefFilter closed = believing(listOf(kDoorOp));
		EXPECT_FALSE(pathThrough(mesh, kOutside, kInside, 0, closed).reachable);
		EXPECT_FALSE(pathThrough(mesh, kInside, kOutside, 0, closed).reachable);
		EXPECT_FALSE(pathThrough(mesh, kOutside, inDoorway, 0, closed).reachable);
		EXPECT_FALSE(pathThrough(mesh, inDoorway, kOutside, 0, closed).reachable);

		// The closing of another door is no matter of this one's.
		const BeliefFilter other = believing(listOf(kDoorOp + 1));
		EXPECT_EQ(pathThrough(mesh, kOutside, kInside, 0, other).points, pathThrough(mesh, kOutside, kInside, 0, believing(nullptr)).points);
		EXPECT_TRUE(pathThrough(mesh, inDoorway, kOutside, 0, other).reachable);
		EXPECT_TRUE(pathThrough(mesh, inDoorway, kInside, 0, other).reachable);
	}

	// In a wall he hasn't seen there is no door to be closed.
	EXPECT_TRUE(pathThrough(mesh, kOutside, kInside, 0, BeliefFilter{&none, &none, listOf(kDoorOp)}).reachable);
}

TEST(PathQuery, BeliefKnowingAnyWallOfAJunctionBlocksIt) {
	const NavMesh mesh = buildNavMesh(tJunction(/*junctionIsGroup=*/true));

	// The through wall seen from the north, the stub (the junction's lowest id) not: the junction is
	// known, so the route goes round an end of the through wall.
	std::unordered_set<std::uint64_t> through{static_cast<std::uint64_t>(kThroughWest), static_cast<std::uint64_t>(kThroughEast)};
	std::unordered_set<std::uint64_t> noOps;
	const PathResult				  around = pathThrough(mesh, kNorthOfT, kSouthOfT, 0, BeliefFilter{&through, &noOps});
	ASSERT_TRUE(around.reachable);
	EXPECT_FALSE(pathHitsRing(around, kTJunctionRing)) << "a junction one of whose walls is known blocks";

	// The stub alone known blocks it the same.
	std::unordered_set<std::uint64_t> stub{static_cast<std::uint64_t>(kStub)};
	EXPECT_FALSE(pathHitsRing(pathThrough(mesh, kNorthOfT, kSouthOfT, 0, BeliefFilter{&stub, &noOps}), kTJunctionRing));

	// No wall of the junction known: it is absent, and the route runs straight through it.
	std::unordered_set<std::uint64_t> noSegs;
	const PathResult				  straight = pathThrough(mesh, kNorthOfT, kSouthOfT, 0, BeliefFilter{&noSegs, &noOps});
	ASSERT_TRUE(straight.reachable);
	EXPECT_EQ(straight.points.size(), 2u);
	EXPECT_TRUE(pathHitsRing(straight, kTJunctionRing));

	// A group tag whose list the mesh has lost reads as known, so it never opens a way where knowing
	// nothing would cross it. A debug build stops at the assert first.
	NavMesh lost = mesh;
	lost.blockerGroups.clear();
	EXPECT_DEBUG_DEATH(
		{
			const PathResult lostPath = pathThrough(lost, kNorthOfT, kSouthOfT, 0, BeliefFilter{&noSegs, &noOps});
			ASSERT_TRUE(lostPath.reachable);
			EXPECT_FALSE(pathHitsRing(lostPath, kTJunctionRing));
		},
		"group != nullptr");

	// Truth is what it was with the junction tagged as one plain wall.
	const NavMesh plain = buildNavMesh(tJunction(/*junctionIsGroup=*/false));
	const PathResult truth = pathThrough(mesh, kNorthOfT, kSouthOfT, 0);
	ASSERT_TRUE(truth.reachable);
	EXPECT_EQ(truth.points, pathThrough(plain, kNorthOfT, kSouthOfT, 0).points);
	EXPECT_FALSE(pathHitsRing(truth, kTJunctionRing));
}

// A corner of two blockers and a cross of four, each with one blocker known: the one known is the
// corner's higher id, then one arm of the cross. Its junction blocks; with none known it is absent.
TEST(PathQuery, BeliefKnowingOneBlockerOfACornerOrACrossBlocksTheJunction) {
	const std::vector<Vec2i64> square	= {{1900, 1900}, {2100, 1900}, {2100, 2100}, {1900, 2100}};
	// Off the square's diagonal, so the straight line crosses its sides, not its corners.
	const Vec2i64			   northEast{2700, 1400};
	const Vec2i64			   southWest{1300, 2700};
	const NavInputPolygon	   west		= blocked({{0, 1900}, {1900, 1900}, {1900, 2100}, {0, 2100}}, 30);
	const NavInputPolygon	   south	= blocked({{1900, 2100}, {2100, 2100}, {2100, 4000}, {1900, 4000}}, 31);
	const NavInputPolygon	   east		= blocked({{2100, 1900}, {4000, 1900}, {4000, 2100}, {2100, 2100}}, 32);
	const NavInputPolygon	   north	= blocked({{1900, 0}, {2100, 0}, {2100, 1900}, {1900, 1900}}, 33);
	const std::unordered_set<std::uint64_t> none;
	const std::unordered_set<std::uint64_t> noOps;

	struct Junction {
		std::vector<NavInputPolygon>	  arms;
		std::unordered_set<std::uint64_t> known;
	};
	const Junction corner{{west, south}, {31}};
	const Junction cross{{west, south, east, north}, {30}};
	for (const Junction& shape : {corner, cross}) {
		SCOPED_TRACE(shape.arms.size());
		NavMeshInput input;
		input.polygons.push_back(border({{-2000, -2000}, {6000, -2000}, {6000, 6000}, {-2000, 6000}}));
		NavInputPolygon ring = blocked(square, kBlockerGroupTagBase + 2);
		for (const NavInputPolygon& arm : shape.arms) {
			input.polygons.push_back(arm);
			ring.blockerGroup.push_back(arm.provenanceId);
		}
		input.polygons.push_back(std::move(ring));
		const NavMesh mesh = buildNavMesh(input);

		const PathResult known = pathThrough(mesh, northEast, southWest, 0, BeliefFilter{&shape.known, &noOps});
		ASSERT_TRUE(known.reachable);
		EXPECT_FALSE(pathHitsRing(known, square));
		const PathResult blind = pathThrough(mesh, northEast, southWest, 0, BeliefFilter{&none, &noOps});
		ASSERT_TRUE(blind.reachable);
		EXPECT_TRUE(pathHitsRing(blind, square));
	}
}

// ---------------------------------------------------------------------------
// Corridor-width filtering: a too-narrow gap yields no path (not a clipping
// path). Gaps are bounded by common-knowledge terrain; doors by their clear
// width. Thresholds are exact (floored mm diameter vs 2*radius).
// ---------------------------------------------------------------------------

TEST(PathQuery, NarrowGapAdmitsAgentThatFits) {
	// Gap is 400 mm. An agent of radius 150 (diameter 300 <= 400) fits and routes
	// through; the same query at radius 0 also routes (sanity).
	NavMesh m = buildNavMesh(buildGappedBand());
	const Vec2i64 below{2000, 300};
	const Vec2i64 above{2000, 1700};

	PathResult fits = pathThrough(m, below, above, 150);
	ASSERT_TRUE(fits.reachable) << "an agent narrower than the gap must pass";
	EXPECT_EQ(fits.points.front(), below);
	EXPECT_EQ(fits.points.back(), above);
	// The route threads the gap: some segment crosses the gap mouth line x in
	// [1800,2200] at the band's centre y=1000.
	bool throughGap = false;
	for (std::size_t i = 0; i + 1 < fits.points.size(); ++i) {
		SegmentIntersection si =
			intersectSegments(fits.points[i], fits.points[i + 1], Vec2i64{1800, 1000}, Vec2i64{2200, 1000});
		if (si.relation == SegmentRelation::ProperCrossing || si.relation == SegmentRelation::EndpointTouch) {
			throughGap = true;
		}
	}
	EXPECT_TRUE(throughGap) << "the path must thread the 400 mm gap";
}

TEST(PathQuery, NarrowGapRejectsAgentTooWide) {
	// Same 400 mm gap. An agent of radius 201 (diameter 402 > 400) does not fit:
	// no path, and crucially NOT a clipping path through the gap.
	NavMesh m = buildNavMesh(buildGappedBand());
	const Vec2i64 below{2000, 300};
	const Vec2i64 above{2000, 1700};

	PathResult tooWide = pathThrough(m, below, above, 201);
	EXPECT_FALSE(tooWide.reachable) << "an agent wider than the gap must be rejected";
	EXPECT_TRUE(tooWide.points.empty());
}

TEST(PathQuery, GapWidthThresholdIsExact) {
	// Gap is exactly 400 mm. Diameter == width passes (radius 200), diameter one mm
	// over fails (radius 201): the integer threshold is exact, no float slack.
	NavMesh m = buildNavMesh(buildGappedBand());
	const Vec2i64 below{2000, 300};
	const Vec2i64 above{2000, 1700};

	EXPECT_TRUE(pathThrough(m, below, above, 200).reachable) << "diameter 400 == gap 400 must pass";
	EXPECT_FALSE(pathThrough(m, below, above, 201).reachable) << "diameter 402 > gap 400 must fail";
}

TEST(PathQuery, SliverStripPassesWhatFitsItsWidth) {
	// A long thin strip with staggered corners along both sides triangulates into high-
	// aspect slivers between its mesh edges, which bound widths like obstacles: the
	// strip's 40 mm, never a sliver's altitude.
	NavMesh m = buildNavMesh(sliverStrip());
	ASSERT_GT(m.triangles.size(), 20u);

	const Vec2i64 a{200, 20};
	const Vec2i64 b{5800, 20};
	PathResult	  p = pathThrough(m, a, b, 15); // diameter 30, inside the 40 mm strip
	ASSERT_TRUE(p.reachable) << "slivers must not block an agent that fits the strip";
	EXPECT_EQ(p.points.front(), a);
	EXPECT_EQ(p.points.back(), b);
	EXPECT_FALSE(pathThrough(m, a, b, 21).reachable) << "diameter 42 is wider than the strip";
}

TEST(PathQuery, DoorRejectsAgentWiderThanClearWidth) {
	// Closed room with a 200 mm-clear-width door in the bottom wall. An agent of
	// radius 150 (diameter 300 > 200) cannot fit the door; radius 80 (diameter 160 <
	// 200) can. Clear width drives the gate.
	NavMesh m = buildNavMesh(clearWidthRoom());
	const Vec2i64 start{1500, 500};	 // exterior
	const Vec2i64 goal{1500, 1500};	 // room interior

	EXPECT_TRUE(pathThrough(m, start, goal, 80).reachable) << "agent narrower than the door passes";
	PathResult tooWide = pathThrough(m, start, goal, 150);
	EXPECT_FALSE(tooWide.reachable) << "agent wider than the 200 mm door is rejected";
	EXPECT_TRUE(tooWide.points.empty());
}

// ---------------------------------------------------------------------------
// Corridor width against walls: the stored widths leave walls out, since which walls block
// depends on belief, and the query measures the same width again against the walls its
// belief holds. A gap between two walls narrower than the disc is refused.
// ---------------------------------------------------------------------------

namespace {

	bool passesWallGap(const NavMesh& m, std::int64_t gap, std::int64_t radius, const BeliefFilter& belief = {}) {
		return pathThrough(m, belowWallGap(gap), aboveWallGap(gap), radius, belief).reachable;
	}

} // namespace

// The thresholds are exact, as they are between water: a 400 mm gap refuses a disc of radius
// 300 and passes 200, and a 600 mm gap passes 300 and refuses 301.
TEST(PathQuery, WallGapRefusesADiscWiderThanIt) {
	const NavMesh narrow = buildNavMesh(buildWallGap(400));
	EXPECT_FALSE(passesWallGap(narrow, 400, 300));
	EXPECT_TRUE(passesWallGap(narrow, 400, 200));
	EXPECT_FALSE(passesWallGap(narrow, 400, 201));
	const NavMesh wide = buildNavMesh(buildWallGap(600));
	EXPECT_TRUE(passesWallGap(wide, 600, 300));
	EXPECT_FALSE(passesWallGap(wide, 600, 301));
}

// A wall a belief does not know is absent, so the gap is refused only when both walls are known.
TEST(PathQuery, WallGapCountsOnlyTheWallsTheBeliefKnows) {
	const NavMesh							m = buildNavMesh(buildWallGap(400));
	const std::unordered_set<std::uint64_t> noOpenings;
	const std::unordered_set<std::uint64_t> both = knowing({kWestWall, kEastWall});
	const std::unordered_set<std::uint64_t> west = knowing({kWestWall});
	const std::unordered_set<std::uint64_t> east = knowing({kEastWall});
	const std::unordered_set<std::uint64_t> none;
	EXPECT_FALSE(passesWallGap(m, 400, 300, {&both, &noOpenings}));
	EXPECT_TRUE(passesWallGap(m, 400, 300, {&west, &noOpenings}));
	EXPECT_TRUE(passesWallGap(m, 400, 300, {&east, &noOpenings}));
	EXPECT_TRUE(passesWallGap(m, 400, 300, {&none, &noOpenings}));
}

// A wall ending in a point 300 mm short of another wall's flat side: the gap is from that
// vertex to the side, and passes a disc of 300 mm and no wider.
TEST(PathQuery, WallEndBesideAWallSideIsTheirGap) {
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}}));
	in.polygons.push_back(blocked({{-10, 2000}, {4010, 2000}, {4010, 2200}, {-10, 2200}}, 20));
	in.polygons.push_back(blocked({{1800, -10}, {2200, -10}, {2000, 1700}}, 21));
	const NavMesh m = buildNavMesh(in);
	const Vec2i64 west{500, 1000};
	const Vec2i64 east{3500, 1000};
	EXPECT_TRUE(pathThrough(m, west, east, 150).reachable);
	EXPECT_FALSE(pathThrough(m, west, east, 151).reachable);
	EXPECT_FALSE(pathThrough(m, west, east, 300).reachable);
}

namespace {

	// Floored distance from p to segment [a, b], exact for these sizes in double: every
	// difference is formed in integers first.
	double distanceToSegmentMm(const Vec2i64& p, const Vec2i64& a, const Vec2i64& b) {
		const double abx = static_cast<double>(b.x - a.x);
		const double aby = static_cast<double>(b.y - a.y);
		const double apx = static_cast<double>(p.x - a.x);
		const double apy = static_cast<double>(p.y - a.y);
		const double t	 = std::clamp((apx * abx + apy * aby) / (abx * abx + aby * aby), 0.0, 1.0);
		const double dx	 = apx - t * abx;
		const double dy	 = apy - t * aby;
		return std::sqrt(dx * dx + dy * dy);
	}

} // namespace

// Two walls in a line with a gap between their ends, the whole layout turned through 52
// angles 7 degrees apart from 1 (odd and even ones alike), near the origin and 20 km out, so every corner is rounded to the millimetre
// differently: each gap narrower than the disc is refused and each at or over it passes. The
// gap is the least distance between the two rounded end edges.
TEST(PathQuery, WallGapAtAnyAngleRefusesExactlyBelowTheDisc) {
	constexpr std::int64_t kRadius = 300;
	int					   refused = 0;
	int					   passed  = 0;
	for (const Vec2i64 origin : {Vec2i64{0, 0}, Vec2i64{20'000'000, -7'000'000}}) {
		for (int step = 1; step < 360; step += 7) {
			const double angle = 2.0 * 3.14159265358979323846 * step / 360.0;
			const double ux	   = std::cos(angle);
			const double uy	   = std::sin(angle);
			auto		 at	   = [&](double along, double across) {
				   return Vec2i64{origin.x + std::llround(along * ux - across * uy), origin.y + std::llround(along * uy + across * ux)};
			};
			for (const std::int64_t gap : {500, 599, 600, 601}) {
				const double west = -static_cast<double>(gap / 2);
				const double east = static_cast<double>(gap - gap / 2);
				NavMeshInput in;
				in.polygons.push_back(border({at(-3000, -3000), at(3000, -3000), at(3000, 3000), at(-3000, 3000)}));
				const std::vector<Vec2i64> westWall = {at(-5000, -100), at(west, -100), at(west, 100), at(-5000, 100)};
				const std::vector<Vec2i64> eastWall = {at(east, -100), at(5000, -100), at(5000, 100), at(east, 100)};
				in.polygons.push_back(blocked(westWall, kWestWall));
				in.polygons.push_back(blocked(eastWall, kEastWall));
				const double actual = std::min({distanceToSegmentMm(westWall[1], eastWall[0], eastWall[3]), distanceToSegmentMm(westWall[2], eastWall[0], eastWall[3]),
												distanceToSegmentMm(eastWall[0], westWall[1], westWall[2]), distanceToSegmentMm(eastWall[3], westWall[1], westWall[2])});
				if (std::abs(actual - 2.0 * kRadius) < 1e-6 && actual != 2.0 * kRadius) {
					continue; // too near the threshold to say in double which side it is on
				}
				const bool	  fits	   = actual >= 2.0 * kRadius;
				const NavMesh m		   = buildNavMesh(in);
				const bool	  reachable = pathThrough(m, at(0, -1500), at(0, 1500), kRadius).reachable;
				EXPECT_EQ(reachable, fits) << "angle step " << step << " origin (" << origin.x << ", " << origin.y << ") gap " << gap << " actual " << actual;
				(reachable ? passed : refused) += 1;
			}
		}
	}
	EXPECT_GT(refused, 52);
	EXPECT_GT(passed, 104);
}

// A wall beside water: the gap between them is refused when the wall is known, and a belief
// that has not seen the wall walks through where it stands.
TEST(PathQuery, WallBesideWaterRefusesItsGapOnlyWhenTheWallIsKnown) {
	const NavMesh							m = buildNavMesh(buildWallGap(400, -11));
	const std::unordered_set<std::uint64_t> noOpenings;
	const std::unordered_set<std::uint64_t> wall = knowing({kWestWall});
	const std::unordered_set<std::uint64_t> none;
	EXPECT_FALSE(passesWallGap(m, 400, 300));
	EXPECT_FALSE(passesWallGap(m, 400, 300, {&wall, &noOpenings}));
	EXPECT_TRUE(passesWallGap(m, 400, 300, {&none, &noOpenings}));
	EXPECT_TRUE(passesWallGap(m, 400, 150, {&wall, &noOpenings}));
}

// A 0.9 m door in a wall, its span a door face between the wall's flanks as construction
// builds it: the walls either side are 0.9 m apart, so a colonist passes. A guard that the
// wall gate never shuts a door its disc fits; a disc wider than the door is refused by the
// door's clear width.
TEST(PathQuery, DoorBetweenWallsPassesUpToItsClearWidth) {
	const NavMesh m = buildNavMesh(doorBetweenWalls());

	EXPECT_TRUE(pathThrough(m, kOutside, kInside, 300).reachable);
	EXPECT_TRUE(pathThrough(m, kOutside, kInside, 450).reachable) << "diameter 900 is the clear width";
	EXPECT_FALSE(pathThrough(m, kOutside, kInside, 451).reachable);
	const std::unordered_set<std::uint64_t> walls = knowing({kSegN, kSegS, kSegW, kSegE});
	const std::unordered_set<std::uint64_t> door  = knowing({kDoorOp});
	EXPECT_TRUE(pathThrough(m, kOutside, kInside, 300, BeliefFilter{&walls, &door}).reachable);
}

// A junction's face stands for every wall in its group (a seam closure's the same way): a
// belief that knows any one of them measures the gap from it. Here the junction runs beside
// water, 400 mm short of wall 40; believed absent, the gap is the 600 mm from the water. Its
// walls stand well away from the gap.
TEST(PathQuery, KnowingOneWallOfAJunctionMeasuresTheGapFromIt) {
	constexpr std::int64_t kNorthArm = 30;
	constexpr std::int64_t kSouthArm = 31;
	constexpr std::int64_t kFarWall	 = 40;
	NavMeshInput		   in;
	in.polygons.push_back(border({{0, 0}, {4000, 0}, {4000, 2000}, {0, 2000}}));
	in.polygons.push_back(water({{-10, -10}, {1800, -10}, {1800, 2010}, {-10, 2010}}, -5));
	NavInputPolygon junction = blocked({{1800, -10}, {2000, -10}, {2000, 2010}, {1800, 2010}}, kBlockerGroupTagBase + 5);
	junction.blockerGroup	 = {kNorthArm, kSouthArm};
	in.polygons.push_back(std::move(junction));
	in.polygons.push_back(blocked({{3600, 200}, {3800, 200}, {3800, 300}, {3600, 300}}, kNorthArm));
	in.polygons.push_back(blocked({{3600, 1700}, {3800, 1700}, {3800, 1800}, {3600, 1800}}, kSouthArm));
	in.polygons.push_back(blocked({{2400, 900}, {4010, 900}, {4010, 1100}, {2400, 1100}}, kFarWall));
	const NavMesh m = buildNavMesh(in);
	const Vec2i64 below{2200, 300};
	const Vec2i64 above{2200, 1700};

	const std::unordered_set<std::uint64_t> noOpenings;
	const std::unordered_set<std::uint64_t> southAndFar = knowing({kSouthArm, kFarWall});
	const std::unordered_set<std::uint64_t> northAndFar = knowing({kNorthArm, kFarWall});
	const std::unordered_set<std::uint64_t> farOnly		= knowing({kFarWall});
	EXPECT_FALSE(pathThrough(m, below, above, 300).reachable);
	EXPECT_FALSE(pathThrough(m, below, above, 300, BeliefFilter{&southAndFar, &noOpenings}).reachable);
	EXPECT_FALSE(pathThrough(m, below, above, 300, BeliefFilter{&northAndFar, &noOpenings}).reachable);
	EXPECT_TRUE(pathThrough(m, below, above, 300, BeliefFilter{&farOnly, &noOpenings}).reachable);
}

// A walker held at a gap's mouth, his disc over the gap's corners, stands in a triangle the
// width gates do not judge (the start's), so he is routed away; never on through the gap.
TEST(PathQuery, StartAtATooNarrowWallGapsMouthRoutesAway) {
	const NavMesh m = buildNavMesh(buildWallGap(400));
	const Vec2i64 atMouth{2000, 880};
	EXPECT_TRUE(pathThrough(m, atMouth, belowWallGap(400), 300).reachable);
	EXPECT_TRUE(pathThrough(m, atMouth, {3500, 300}, 300).reachable);
	EXPECT_FALSE(pathThrough(m, atMouth, aboveWallGap(400), 300).reachable);
}

TEST(PathQuery, ObtuseVertexPinchIsRespected) {
	// Two triangular obstacles (CK) with tips facing each other across the channel,
	// tips at (1700,1000) and (2300,1000). The binding constriction is the 600 mm
	// distance between those two obstacle VERTICES (Demyen Case 1, an obtuse squeeze:
	// the perpendicular foot from one tip onto the other obstacle's edges lies outside
	// them, so a vertex is the closest feature). It is the only way from below to above.
	NavMesh m = buildNavMesh(facingTips());

	const Vec2i64 below{2000, 200};
	const Vec2i64 above{2000, 1800};

	// An agent with diameter == the 600 mm vertex gap fits; one mm wider does not.
	EXPECT_TRUE(pathThrough(m, below, above, 300).reachable) << "diameter 600 == vertex gap must pass";
	PathResult tooWide = pathThrough(m, below, above, 301);
	EXPECT_FALSE(tooWide.reachable) << "diameter 602 > vertex gap must be rejected";
	EXPECT_TRUE(tooWide.points.empty());
}

TEST(PathQuery, TerrainSentinelBlocksEvenWithEmptyBelief) {
	// A terrain obstacle (negative provenance sentinel, like water) always
	// blocks: belief does not apply to common-knowledge terrain. A full-width water
	// band partitions the border; no route across under empty belief OR truth.
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {2000, 0}, {2000, 2000}, {0, 2000}}));
	in.polygons.push_back(blocked({{0, 900}, {2000, 900}, {2000, 1100}, {0, 1100}}, -1)); // water sentinel
	NavMesh m = buildNavMesh(in);

	const Vec2i64 below{1000, 300};
	const Vec2i64 above{1000, 1700};
	std::unordered_set<std::uint64_t> noSegs;
	std::unordered_set<std::uint64_t> noOps;
	BeliefFilter belief{&noSegs, &noOps};

	EXPECT_FALSE(pathThrough(m, below, above, 0, belief).reachable);
	EXPECT_FALSE(pathThrough(m, below, above, 0).reachable);
}

namespace {

	// A mesh limit of 10 m round the origin, and a placed obstacle rising from below it
	// to a point about 1 m under its top corner: the only way from west to east passes
	// between that point and the mesh edge.
	struct EdgeGap {
		std::vector<Vec2i64> limit = limitPolygon({0, 0}, 10000);
		NavInputPolygon		 ground{limit, false, 1};
		NavInputPolygon		 spike = blocked({{-500, -12000}, {500, -12000}, {0, limit[4].y - 1020}}, -2);
		// The ground a second limit adds round the first's top, so its edge there dissolves.
		NavInputPolygon above{limitPolygon({0, 8000}, 10000), false, 1};
		Vec2i64			west{-5000, 0};
		Vec2i64			east{5000, 0};
	};

	bool freshPasses(const std::vector<NavInputPolygon>& polygons, const EdgeGap& g, std::int64_t radius) {
		NavMeshInput in;
		in.polygons = polygons;
		return pathThrough(buildNavMesh(in), g.west, g.east, radius).reachable;
	}

} // namespace

// Outside the mesh is impassable, so its edge narrows corridors like an obstacle: the 1 m
// gap between a placed obstacle and the mesh edge passes an 800 mm disc and shuts on a
// 1.2 m one.
TEST(PathQuery, MeshEdgeNarrowsCorridors) {
	const EdgeGap g;
	EXPECT_TRUE(freshPasses({g.ground, g.spike}, g, 400));
	EXPECT_FALSE(freshPasses({g.ground, g.spike}, g, 600));
	EXPECT_TRUE(freshPasses({g.ground}, g, 600)) << "without the obstacle the way is open";
	EXPECT_TRUE(freshPasses({g.ground, g.spike, g.above}, g, 600)) << "more ground beside it, and there is no edge there";
}

namespace {

	// The floor triangles at vertex `at`, and how many of them have neither of their two
	// edges at it on an obstacle (the mesh edge or a blocked face).
	struct Fan {
		int triangles = 0;
		int clear	  = 0;
	};

	Fan floorFanAt(const NavMesh& m, const Vec2i64& at) {
		Fan fan;
		for (const NavTriangle& t : m.triangles) {
			if (!isFloorFace(t)) {
				continue;
			}
			for (int i = 0; i < 3; ++i) {
				if (m.vertices[t.v[static_cast<std::size_t>(i)]] != at) {
					continue;
				}
				++fan.triangles;
				bool open = true;
				for (const int e : {i, (i + 2) % 3}) {
					const std::int32_t nb = t.neighbor[static_cast<std::size_t>(e)];
					open = open && nb >= 0 && isFloorFace(m.triangles[static_cast<std::size_t>(nb)]);
				}
				fan.clear += open ? 1 : 0;
			}
		}
		return fan;
	}

	std::int64_t floorDistance(const Vec2i64& a, const Vec2i64& b) {
		const Vec2i64 d = b - a;
		auto		  k = static_cast<std::int64_t>(std::sqrt(static_cast<double>(d.x * d.x + d.y * d.y)));
		while (k * k > d.x * d.x + d.y * d.y) {
			--k;
		}
		while ((k + 1) * (k + 1) <= d.x * d.x + d.y * d.y) {
			++k;
		}
		return k;
	}

	// A disc fits the waist between corners p and q exactly when its diameter is at most
	// |pq|: one 10 mm under passes and one 10 mm over is refused.
	void expectWaist(const NavMesh& m, const Vec2i64& p, const Vec2i64& q, const Vec2i64& west, const Vec2i64& east, const std::string& what) {
		const std::int64_t waist = floorDistance(p, q);
		for (const Vec2i64& corner : {p, q}) {
			const Fan fan = floorFanAt(m, corner);
			EXPECT_GE(fan.triangles, 3) << what << ": the fan at (" << corner.x << ", " << corner.y << ")";
			EXPECT_GE(fan.clear, 1) << what << ": a fan triangle at (" << corner.x << ", " << corner.y << ") with no obstacle edge there";
		}
		EXPECT_TRUE(pathThrough(m, west, east, (waist - 10) / 2).reachable) << what << ": waist " << waist;
		EXPECT_FALSE(pathThrough(m, west, east, (waist + 10) / 2).reachable) << what << ": waist " << waist;
	}

} // namespace

// Two overlapping limits meet at two reflex corners, the only way between them: the waist
// between those corners admits a disc that fits it and refuses one that does not.
TEST(PathQuery, WaistBetweenTwoLimitsIsItsCornerGap) {
	const std::int64_t circumradius = limitCircumradius(10000);
	for (const std::int64_t overlap : {150, 199, 260, 400}) {
		for (const std::int64_t rise : {0, 120, 350}) {
			const std::vector<Vec2i64> left	 = limitPolygon({0, 0}, 10000);
			const std::vector<Vec2i64> right = limitPolygon({2 * circumradius - overlap, rise}, 10000);
			NavMeshInput			   in;
			in.polygons.push_back(border(left));
			in.polygons.push_back(border(right));
			const NavMesh m = buildNavMesh(in);

			std::vector<Vec2i64> corners;
			for (const Vec2i64& v : m.vertices) {
				if (std::find(left.begin(), left.end(), v) == left.end() && std::find(right.begin(), right.end(), v) == right.end()) {
					corners.push_back(v);
				}
			}
			const std::string what = "overlap " + std::to_string(overlap) + " rise " + std::to_string(rise);
			ASSERT_EQ(corners.size(), 2u) << what;
			expectWaist(m, corners[0], corners[1], {-5000, 3000}, {2 * circumradius - overlap + 5000, rise - 3000}, what);
		}
	}
}

// The same waist between two placed obstacles whose corners face each other across open
// ground, no edge of one parallel to an edge of the other.
TEST(PathQuery, WaistBetweenFacingCornersIsTheirGap) {
	for (const std::int64_t gap : {600, 1000, 1500}) {
		for (const std::int64_t shift : {0, 250}) {
			const Vec2i64 top{0, gap / 2};
			const Vec2i64 bottom{shift, -(gap - gap / 2)};
			NavMeshInput  in;
			in.polygons.push_back(border({{-8000, -8000}, {8000, -8000}, {8000, 8000}, {-8000, 8000}}));
			in.polygons.push_back(blocked({top, {1300, 8010}, {-1100, 8010}}, -2));
			in.polygons.push_back(blocked({bottom, {shift - 1200, -8010}, {shift + 1000, -8010}}, -3));
			const NavMesh m = buildNavMesh(in);
			expectWaist(m, top, bottom, {-5000, 0}, {5000, 0}, "gap " + std::to_string(gap) + " shift " + std::to_string(shift));
		}
	}
}

// --- Placed obstacles ------------------------------------------------------------

namespace {

	constexpr std::int64_t kObstacleTag = -2;

	NavInputPolygon obstacleRect(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
		return {{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, true, kObstacleTag};
	}

	double polylineLength(const PathResult& p) {
		double length = 0.0;
		for (std::size_t i = 1; i < p.points.size(); ++i) {
			length += std::hypot(static_cast<double>(p.points[i].x - p.points[i - 1].x), static_cast<double>(p.points[i].y - p.points[i - 1].y));
		}
		return length;
	}

	NavInputPolygon field() {
		return {{{0, 0}, {20000, 0}, {20000, 12000}, {0, 12000}}, false, 1};
	}

	// A 20 x 12 m field split at y = 6 m by a row of obstacle squares from x = 2 m to x =
	// 18 m, open at both ends, with `gap` mm between them.
	NavMesh obstacleRowMesh(std::int64_t gap = 0) {
		NavMeshInput in;
		in.polygons.push_back(field());
		for (std::int64_t x = 2000; x < 18000; x += 1000) {
			in.polygons.push_back(obstacleRect(x, 5800, x + 1000 - gap, 6200));
		}
		return buildNavMesh(in);
	}

} // namespace

// Placed obstacles block: a goal walled in by a ring of obstacles is no path, and obstacles 200 mm
// apart stay shut to a 600 mm disc, which goes round an end, while a point walks through
// the gap.
TEST(PathQuery, PlacedObstaclesBlock) {
	NavMeshInput in;
	in.polygons.push_back({{{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}, false, 1});
	in.polygons.push_back(obstacleRect(3000, 3000, 7000, 3500));
	in.polygons.push_back(obstacleRect(3000, 6500, 7000, 7000));
	in.polygons.push_back(obstacleRect(3000, 3000, 3500, 7000));
	in.polygons.push_back(obstacleRect(6500, 3000, 7000, 7000));
	EXPECT_FALSE(pathThrough(buildNavMesh(in), {1000, 5000}, {5000, 5000}, 0).reachable);

	const NavMesh m = obstacleRowMesh(200);
	const Vec2i64 start{10100, 4000};
	const Vec2i64 goal{10100, 8000};
	const PathResult point = pathThrough(m, start, goal, 0);
	ASSERT_TRUE(point.reachable);
	EXPECT_LT(polylineLength(point), 6000.0) << "a point walks through the 200 mm gap";
	const PathResult round = pathThrough(m, start, goal, 300);
	ASSERT_TRUE(round.reachable);
	EXPECT_GT(polylineLength(round), 12000.0) << "the disc goes round an end";
	// What the search compares goals by is the length with the corners cut.
	EXPECT_LE(round.cost, polylineLength(round));
	EXPECT_LE(polylineLength(round), 1.01 * round.cost);
}

// Start and goal in one triangle: the walk is the straight line and costs its length.
TEST(PathQuery, OneTriangleWalkCostsItsLength) {
	NavMeshInput in;
	in.polygons.push_back({{{0, 0}, {10000, 0}, {0, 10000}}, false, 1});
	const PathResult plain = pathThrough(buildNavMesh(in), {1000, 1000}, {1600, 1800}, 0);
	ASSERT_TRUE(plain.reachable);
	EXPECT_EQ(plain.points.size(), 2u);
	EXPECT_NEAR(plain.cost, 1000.0, 1e-6);
}

// A start or goal on a placed obstacle's edge stands on the floor beside it.
TEST(PathQuery, AnEndOnAnObstacleEdgeStandsOnTheFloor) {
	NavMeshInput in;
	in.polygons.push_back({{{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}, false, 1});
	in.polygons.push_back(obstacleRect(4000, 4000, 6000, 6000));
	const NavMesh m = buildNavMesh(in);
	// On the obstacle's east edge, where its faces' corners sort before the floor's.
	for (const auto& [a, b] : std::vector<std::pair<Vec2i64, Vec2i64>>{{{6000, 5000}, {9000, 5000}}, {{9000, 5000}, {6000, 5000}}, {{6000, 6000}, {9000, 6000}}}) {
		const PathResult r = pathThrough(m, a, b, 0);
		ASSERT_TRUE(r.reachable) << "from (" << a.x << ", " << a.y << ")";
		EXPECT_NEAR(r.cost, 3000.0, 1e-6);
	}
}

// Corner classes are kept per mesh state. A mesh assigned another's content in place,
// buffers and all, answers as that content does: a door span where an obstacle stood is no
// corner to keep clear of.
TEST(PathQuery, AMeshRebuiltInPlaceForgetsItsCorners) {
	auto build = [](NavInputPolygon square) {
		NavMeshInput in;
		in.polygons.push_back({{{0, 0}, {10000, 0}, {10000, 10000}, {0, 10000}}, false, 1});
		in.polygons.push_back(std::move(square));
		return buildNavMesh(in);
	};
	NavMesh		  m		= build(obstacleRect(4000, 4000, 6000, 6000));
	const NavMesh door	= build({{{4000, 4000}, {6000, 4000}, {6000, 6000}, {4000, 6000}}, true, 7, 3});
	// 100 mm inside the square's north edge: straight through the door span, but past the
	// obstacle only round its corners.
	const Vec2i64	 start{1000, 4100};
	const Vec2i64	 goal{9000, 4100};
	const PathResult round = pathThrough(m, start, goal, 300);
	ASSERT_TRUE(round.reachable);
	ASSERT_GT(round.points.size(), 2u);
	const void* vertices = m.vertices.data();
	m					 = door;
	ASSERT_EQ(m.vertices.data(), vertices) << "the copy reuses the buffers, as a rebuild at one address can";
	const PathResult again = pathThrough(m, start, goal, 300);
	EXPECT_EQ(again.points, pathThrough(door, start, goal, 300).points);
	EXPECT_EQ(again.points, (std::vector<Vec2i64>{start, goal}));
}

// --- Shortest walks against an exact referee ------------------------------------

namespace {

	NavMesh buildRefereeMesh(const std::vector<Rect>& rects, bool walls = false) {
		return buildNavMesh(refereeInput(rects, walls));
	}

	// Does segment p-q pass through the open interior of rect r?
	bool crossesInterior(const Vec2i64& p, const Vec2i64& q, const Rect& r) {
		double		 lo = 0.0;
		double		 hi = 1.0;
		const double dx = static_cast<double>(q.x - p.x);
		const double dy = static_cast<double>(q.y - p.y);
		auto		 clip = [&](double start, double delta, double min, double max) {
			if (delta == 0.0) {
				if (start <= min || start >= max) {
					hi = -1.0;
				}
				return;
			}
			double a = (min - start) / delta;
			double b = (max - start) / delta;
			if (a > b) {
				std::swap(a, b);
			}
			lo = std::max(lo, a);
			hi = std::min(hi, b);
		};
		clip(static_cast<double>(p.x), dx, static_cast<double>(r.x0), static_cast<double>(r.x1));
		clip(static_cast<double>(p.y), dy, static_cast<double>(r.y0), static_cast<double>(r.y1));
		return hi - lo > 1e-9;
	}

	// The exact shortest walk from a to b round the rects (radius 0): Dijkstra over the
	// visibility graph of a, b and every rect corner. Independent of the mesh and of
	// pathThrough.
	double refereeLength(const std::vector<Rect>& rects, const Vec2i64& a, const Vec2i64& b) {
		std::vector<Vec2i64> nodes{a, b};
		for (const Rect& r : rects) {
			nodes.insert(nodes.end(), {{r.x0, r.y0}, {r.x1, r.y0}, {r.x1, r.y1}, {r.x0, r.y1}});
		}
		auto visible = [&](const Vec2i64& p, const Vec2i64& q) {
			for (const Rect& r : rects) {
				if (crossesInterior(p, q, r)) {
					return false;
				}
			}
			return true;
		};
		std::vector<double> dist(nodes.size(), std::numeric_limits<double>::infinity());
		std::vector<char>	done(nodes.size(), 0);
		dist[0] = 0.0;
		for (std::size_t round = 0; round < nodes.size(); ++round) {
			std::size_t u = nodes.size();
			for (std::size_t i = 0; i < nodes.size(); ++i) {
				if (done[i] == 0 && (u == nodes.size() || dist[i] < dist[u])) {
					u = i;
				}
			}
			if (u == nodes.size() || std::isinf(dist[u])) {
				break;
			}
			done[u] = 1;
			for (std::size_t v = 0; v < nodes.size(); ++v) {
				if (done[v] == 0 && visible(nodes[u], nodes[v])) {
					const double dx = static_cast<double>(nodes[v].x - nodes[u].x);
					const double dy = static_cast<double>(nodes[v].y - nodes[u].y);
					dist[v]			= std::min(dist[v], dist[u] + std::sqrt(dx * dx + dy * dy));
				}
			}
		}
		return dist[1];
	}

	// In expansions, at the rates of kWorkPerExpansion.
	std::int64_t workOf(const PathResult& walk) {
		return (walk.nodesExpanded * kWorkPerExpansion + walk.clearanceReads * kWorkPerClearanceRead +
				walk.clearanceLookups * kWorkPerClearanceLookup + walk.portalsPulled * kWorkPerPortalPulled +
				walk.stretchesCompared * kWorkPerStretchCompared) /
			   kWorkPerExpansion;
	}

	double walkLength(const PathResult& p) {
		double length = 0.0;
		for (std::size_t i = 1; i < p.points.size(); ++i) {
			const double dx = static_cast<double>(p.points[i].x - p.points[i - 1].x);
			const double dy = static_cast<double>(p.points[i].y - p.points[i - 1].y);
			length += std::sqrt(dx * dx + dy * dy);
		}
		return length;
	}

	std::vector<Vec2i64> refereePoints(std::size_t n) {
		std::mt19937		 rng(19);
		std::vector<Vec2i64> out;
		while (out.size() < n) {
			const Vec2i64 p{1 + static_cast<std::int64_t>(rng() % 5998), 1 + static_cast<std::int64_t>(rng() % 3998)};
			bool		  inside = false;
			for (const Rect& r : refereeRects()) {
				inside = inside || (p.x >= r.x0 && p.x <= r.x1 && p.y >= r.y0 && p.y <= r.y1);
			}
			if (!inside) {
				out.push_back(p);
			}
		}
		return out;
	}

} // namespace

// The search returns the shortest walk at radius 0, checked against an exact referee that
// shares no code with it: wrapping a wall end, doubling back into the C's pocket (the
// goal behind the start, past both bounds of any funnel heading out), threading posts.
// The walk's corners are rounded to the mm, so a few mm either way.
TEST(PathQuery, ShortestWalkMatchesVisibilityGraph) {
	const NavMesh				m	   = buildRefereeMesh(refereeRects());
	const std::vector<Vec2i64> points = refereePoints(160);
	int						   checked = 0;
	for (std::size_t i = 0; i + 1 < points.size(); i += 2) {
		const PathResult walk = pathThrough(m, points[i], points[i + 1], 0);
		ASSERT_TRUE(walk.reachable) << "pair " << i;
		const double exact = refereeLength(refereeRects(), points[i], points[i + 1]);
		EXPECT_NEAR(walkLength(walk), exact, 4.0) << "from (" << points[i].x << ", " << points[i].y << ") to (" << points[i + 1].x << ", "
												 << points[i + 1].y << ")";
		++checked;
	}
	// Into the C's pocket from just outside its back: out round an end and back.
	const Vec2i64	 start{5400, 3000};
	const Vec2i64	 goal{4300, 3000};
	const PathResult uTurn = pathThrough(m, start, goal, 0);
	ASSERT_TRUE(uTurn.reachable);
	EXPECT_NEAR(walkLength(uTurn), refereeLength(refereeRects(), start, goal), 4.0);
	EXPECT_EQ(checked, 80);
}

// Posts where a corridor judged by lengths that are not its own beats a shorter one, for a walk 69 mm longer.
TEST(PathQuery, ALongerCorridorDropsNoShorterOne) {
	const std::vector<Rect> rects{{2200, 700, 2400, 2500}, {2600, 3100, 2700, 3200}, {3800, 2600, 4000, 3900}, {3300, 3200, 3400, 3300}};
	const Vec2i64			start{4500, 3800};
	const Vec2i64			goal{1600, 1000};
	const PathResult		walk = pathThrough(buildRefereeMesh(rects), start, goal, 0);
	ASSERT_TRUE(walk.reachable);
	EXPECT_NEAR(walkLength(walk), refereeLength(rects, start, goal), 4.0);
}

// Walks round a wall and posts against the referee, over many layouts: the shortest walk
// often wraps the wall's end to reach its far side. Two ways the search kept a longer
// one: a goal label pulled exactly kept out a newcomer by its funnel's reach, a bound,
// though the newcomer's walk was shorter (seed 238); and a cone restarted at a corner
// past the next portal, which over-scored corridors that wrap (seeds 7, 8, 14, 17, 20).
// Layouts whose rects touch are skipped: the referee walks between touching rects, the
// mesh does not.
TEST(PathQuery, ShortestWalksWrapWallEnds) {
	int	   checked = 0;
	int	   longer  = 0;
	double worst   = 0.0;
	for (std::uint32_t seed = 0; seed < 300; ++seed) {
		std::mt19937			rng(seed);
		const std::vector<Rect> rects = wallAndPosts(rng);
		bool					touch = false;
		for (std::size_t i = 0; i < rects.size(); ++i) {
			for (std::size_t j = 0; j < i; ++j) {
				const Rect& p = rects[i];
				const Rect& q = rects[j];
				touch		  = touch || !(p.x1 < q.x0 || q.x1 < p.x0 || p.y1 < q.y0 || q.y1 < p.y0);
			}
		}
		if (touch) {
			continue;
		}
		const NavMesh m = buildRefereeMesh(rects);
		for (int pair = 0; pair < 20; ++pair) {
			const Vec2i64 a{between(rng, 1, 5999), between(rng, 1, 3999)};
			const Vec2i64 b{between(rng, 1, 5999), between(rng, 1, 3999)};
			bool		  inside = false;
			for (const Rect& r : rects) {
				for (const Vec2i64& p : {a, b}) {
					inside = inside || (p.x >= r.x0 && p.x <= r.x1 && p.y >= r.y0 && p.y <= r.y1);
				}
			}
			if (inside) {
				continue;
			}
			const PathResult walk = pathThrough(m, a, b, 0);
			const double	 exact = refereeLength(rects, a, b);
			ASSERT_TRUE(walk.reachable);
			EXPECT_NEAR(walkLength(walk), exact, 4.0) << "seed " << seed << " from (" << a.x << ", " << a.y << ") to (" << b.x << ", " << b.y << ")";
			++checked;
			longer += walkLength(walk) > exact + 4.0 ? 1 : 0;
			worst = std::max(worst, (walkLength(walk) - exact) / exact);
		}
	}
	EXPECT_GT(checked, 2000);
	::testing::Test::RecordProperty("pairs", checked);
	::testing::Test::RecordProperty("longer", longer);
	::testing::Test::RecordProperty("worstExcessPermille", std::to_string(1000.0 * worst));
}

namespace {

	struct DiscWalks {
		int	   checked = 0;
		int	   longer  = 0;
		int	   refused = 0; // the referee finds a way the walk does not
		int	   unlike  = 0; // walls walked otherwise than the same rects as placed obstacles
		double worst   = 0.0;
		double worstMm = 0.0;
	};

	// The wall-and-posts layouts for a disc of the colonists' radius, against the referee with every
	// rect grown by the radius and the box's edge, a wall like any rect, moved in by it: its walks
	// keep the radius from each, rounding a corner on the grown square's corner where the disc
	// could cut the arc, so it is no shorter than the disc's shortest walk. A walk longer than it by
	// more than `slackMm` took a longer corridor than it needed. With `walls` the rects are walls
	// under truth, and each walk is also the one the same rects give as placed obstacles, whose
	// gaps the stored widths judge: no wall gap narrower than the disc is threaded.
	DiscWalks discWalksAgainstGrownReferee(bool walls, std::int64_t radius, double slackMm) {
		DiscWalks out;
		for (std::uint32_t seed = 0; seed < 600; ++seed) {
			std::mt19937			rng(seed);
			const std::vector<Rect> rects = wallAndPosts(rng);
			bool					touch = false;
			for (std::size_t i = 0; i < rects.size(); ++i) {
				for (std::size_t j = 0; j < i; ++j) {
					const Rect& p = rects[i];
					const Rect& q = rects[j];
					touch		  = touch || !(p.x1 < q.x0 || q.x1 < p.x0 || p.y1 < q.y0 || q.y1 < p.y0);
				}
			}
			if (touch) {
				continue;
			}
			std::vector<Rect> grown{{-1000, -1000, radius, 5000}, {6000 - radius, -1000, 7000, 5000}, {-1000, -1000, 7000, radius}, {-1000, 4000 - radius, 7000, 5000}};
			for (const Rect& r : rects) {
				grown.push_back({r.x0 - radius, r.y0 - radius, r.x1 + radius, r.y1 + radius});
			}
			const NavMesh m			= buildRefereeMesh(rects, walls);
			const NavMesh obstacles = walls ? buildRefereeMesh(rects) : NavMesh{};
			for (int pair = 0; pair < 20; ++pair) {
				const Vec2i64 a{between(rng, 1, 5999), between(rng, 1, 3999)};
				const Vec2i64 b{between(rng, 1, 5999), between(rng, 1, 3999)};
				bool		  inside = false;
				for (const Rect& r : grown) {
					for (const Vec2i64& p : {a, b}) {
						inside = inside || (p.x >= r.x0 && p.x <= r.x1 && p.y >= r.y0 && p.y <= r.y1);
					}
				}
				if (inside) {
					continue;
				}
				const PathResult walk = pathThrough(m, a, b, radius);
				if (walls) {
					const bool same = walk.points == pathThrough(obstacles, a, b, radius).points;
					EXPECT_TRUE(same) << "seed " << seed << " from (" << a.x << ", " << a.y << ") to (" << b.x << ", " << b.y << ")";
					out.unlike += same ? 0 : 1;
				}
				const double bound = refereeLength(grown, a, b);
				if (std::isinf(bound)) {
					continue;
				}
				if (!walk.reachable) {
					++out.refused;
					continue;
				}
				++out.checked;
				const double excess = walkLength(walk) - bound;
				EXPECT_LE(excess, slackMm) << "seed " << seed << " from (" << a.x << ", " << a.y << ") to (" << b.x << ", " << b.y << ")";
				out.longer += excess > slackMm ? 1 : 0;
				out.worst	= std::max(out.worst, excess / bound);
				out.worstMm = std::max(out.worstMm, excess);
			}
		}
		return out;
	}

	void recordDiscWalks(const DiscWalks& walks) {
		::testing::Test::RecordProperty("pairs", walks.checked);
		::testing::Test::RecordProperty("longer", walks.longer);
		::testing::Test::RecordProperty("unlike", walks.unlike);
		::testing::Test::RecordProperty("worstExcessPermille", std::to_string(1000.0 * walks.worst));
		::testing::Test::RecordProperty("worstExcessMm", std::to_string(walks.worstMm));
	}

} // namespace

// The layouts above for a disc of the colonists' radius, the rects placed obstacles.
TEST(PathQuery, ShortestDiscWalksWrapWallEnds) {
	const DiscWalks walks = discWalksAgainstGrownReferee(/*walls=*/false, 300, 4.0);
	EXPECT_GT(walks.checked, 1000);
	EXPECT_EQ(walks.refused, 0);
	recordDiscWalks(walks);
}

// The same with every rect a wall, under truth: the walls' gaps are measured per query, so each
// walk is the one the rects give as placed obstacles, and none threads a gap narrower than the disc.
TEST(PathQuery, ShortestDiscWalksWrapWallEndsBetweenWalls) {
	const DiscWalks walks = discWalksAgainstGrownReferee(/*walls=*/true, 300, 4.0);
	EXPECT_GT(walks.checked, 1000);
	EXPECT_EQ(walks.refused, 0);
	EXPECT_EQ(walks.unlike, 0);
	recordDiscWalks(walks);
}

namespace {

	enum class Threads { None, NarrowGap, NarrowGapAtAnEnd };

	// Whether a walk threads a gap narrower than the disc: crosses the segment joining the nearest
	// points of two obstacles (rects, the box's sides among them) closer than its diameter, where a
	// disc centred on the segment would overlap one of them. Exact, in integers. A gap whose segment
	// meets one of `ends` (the start's and goal's triangles, which the width gates do not judge) is
	// told apart.
	Threads threadsNarrowGap(const std::vector<Vec2i64>& walk, const std::vector<Rect>& obstacles, std::int64_t radius,
							 const std::vector<std::array<Vec2i64, 3>>& ends) {
		auto nearest = [](std::int64_t lo0, std::int64_t hi0, std::int64_t lo1, std::int64_t hi1) {
			if (hi0 < lo1) {
				return std::pair{hi0, lo1};
			}
			if (hi1 < lo0) {
				return std::pair{lo0, hi1};
			}
			const std::int64_t mid = (std::max(lo0, lo1) + std::min(hi0, hi1)) / 2;
			return std::pair{mid, mid};
		};
		auto side = [](const Vec2i64& o, const Vec2i64& u, const Vec2i64& v) { return cross(u - o, v - o).sign(); };
		auto crosses = [&](const Vec2i64& a, const Vec2i64& b, const Vec2i64& c, const Vec2i64& d) {
			return intersectSegments(a, b, c, d).relation != SegmentRelation::Disjoint;
		};
		auto meets = [&](const std::array<Vec2i64, 3>& tri, const Vec2i64& a, const Vec2i64& b) {
			const bool inside = side(tri[0], tri[1], a) >= 0 && side(tri[1], tri[2], a) >= 0 && side(tri[2], tri[0], a) >= 0;
			return inside || crosses(tri[0], tri[1], a, b) || crosses(tri[1], tri[2], a, b) || crosses(tri[2], tri[0], a, b);
		};
		Threads found = Threads::None;
		for (std::size_t i = 0; i < obstacles.size(); ++i) {
			for (std::size_t j = 0; j < i; ++j) {
				const Rect&		   p  = obstacles[i];
				const Rect&		   q  = obstacles[j];
				const auto		   xs = nearest(p.x0, p.x1, q.x0, q.x1);
				const auto		   ys = nearest(p.y0, p.y1, q.y0, q.y1);
				const Vec2i64	   onP{xs.first, ys.first};
				const Vec2i64	   onQ{xs.second, ys.second};
				const Vec2i64	   gap = onQ - onP;
				if (dot(gap, gap) >= Int128::product(2 * radius, 2 * radius)) {
					continue;
				}
				for (std::size_t k = 1; k < walk.size(); ++k) {
					if (crosses(walk[k - 1], walk[k], onP, onQ)) {
						const bool atEnd = std::any_of(ends.begin(), ends.end(), [&](const std::array<Vec2i64, 3>& tri) { return meets(tri, onP, onQ); });
						if (!atEnd) {
							return Threads::NarrowGap;
						}
						found = Threads::NarrowGapAtAnEnd;
					}
				}
			}
		}
		return found;
	}

} // namespace

// Where the stored all-walls width was measured to a wall the belief holds, the belief's width is
// that width, but at the corner of a wall it does not hold the disc can pass over the corner, and
// the free-apex rule may admit what the width refuses. A layout from the partial-belief walks
// (seed 33) whose only way passes such a corner: refusing there unread loses the way.
TEST(PathQuery, HeldSetterBesideAnUnheldCornerIsMeasured) {
	const std::vector<Rect> rects{{4764, 2649, 4964, 3900}, {2354, 603, 2554, 3297}, {3553, 2522, 3946, 2915}, {3883, 180, 4033, 330},
								  {3040, 3231, 3318, 3509}, {4273, 498, 4732, 957},	  {4058, 1812, 4258, 3470}, {4761, 696, 4961, 2551},
								  {765, 156, 2512, 356},	{881, 3369, 1052, 3540},  {634, 803, 916, 1085}};
	const NavMesh							mesh = buildRefereeMesh(rects, true);
	const std::unordered_set<std::uint64_t> held = knowing({40, 41, 42, 43, 45, 46, 48, 49});
	const std::unordered_set<std::uint64_t> doors;
	// The guarded case is in the mesh: a floor apex at an unheld wall's corner whose stored width
	// refuses the disc and was set by a held wall.
	int guarded = 0;
	for (const NavTriangle& triangle : mesh.triangles) {
		for (std::size_t apex = 0; apex < 3 && triangle.faceBlocker == kNoBlocker; ++apex) {
			const std::int64_t setter = triangle.edgePairWallWidthBlocker[apex];
			const std::int64_t corner = triangle.apexWallBlocker[apex];
			guarded += triangle.edgePairWallWidthMm[apex] < 600 && setter > 0 && held.count(static_cast<std::uint64_t>(setter)) != 0 && corner > 0 &&
							   held.count(static_cast<std::uint64_t>(corner)) == 0
						   ? 1
						   : 0;
		}
	}
	EXPECT_GT(guarded, 0);
	const PathResult walk = pathThrough(mesh, {1421, 1453}, {3019, 1218}, 300, BeliefFilter{&held, &doors});
	EXPECT_TRUE(walk.reachable);
	EXPECT_GT(walk.clearanceReads, 0) << "the free-apex rule reads the corner's faces";
}

// A wall the belief does not hold, filling the 450 mm slot between two it does, with more it does
// not hold closing the slot's ends. Measured from a triangle inside the unheld walls, every wall
// counted, the nearest obstacle is the far edge of the walled block round it, so the stored
// all-walls width there bounds nothing: the slot is measured against the belief and refused,
// and the walk goes round the held walls (its corners there set off from theirs).
TEST(PathQuery, SlotThroughUnheldWallsIsMeasuredFromInsideThem) {
	const NavMesh							mesh  = buildNavMesh(filledSlot());
	const std::unordered_set<std::uint64_t> held  = knowing({1, 2});
	const std::unordered_set<std::uint64_t> doors;
	constexpr std::int64_t					kRadius = 300;
	const PathResult						walk	= pathThrough(mesh, {-2500, 0}, {2500, 0}, kRadius, BeliefFilter{&held, &doors});
	ASSERT_TRUE(walk.reachable);
	// Run to the end, the work billed is all that was done.
	EXPECT_GT(walk.clearanceReads, 0);
	EXPECT_GT(walk.clearanceLookups, 0);
	EXPECT_EQ(workOf(walk), static_cast<std::int64_t>(walk.work));
	for (std::size_t i = 0; i + 1 < walk.points.size(); ++i) {
		const Vec2i64& from = walk.points[i];
		const Vec2i64& to	= walk.points[i + 1];
		if ((from.x < 0) == (to.x < 0) || from.x == to.x) {
			continue;
		}
		const double y = static_cast<double>(from.y) + static_cast<double>(to.y - from.y) * static_cast<double>(-from.x) / static_cast<double>(to.x - from.x);
		EXPECT_GT(std::abs(y), 1025.0) << "segment " << i << " crosses x = 0 at y " << y << ", not round a held wall";
	}
	const PathResult believed = pathThrough(mesh, {-2500, 0}, {0, 0}, 200, BeliefFilter{&held, &doors});
	EXPECT_TRUE(believed.reachable) << "a disc narrower than the slot walks into it";
}

// Every rect a wall, the belief holding a random half of them, at a colonist's radius, against
// referees that share no code with the search. A wide way: the held walls grown by the radius
// into squares (which close more than the disc's rounded reach does) leave one, so a refusal is
// a wide way refused. A narrow way: the walk crosses the segment joining two held walls, or a
// held wall and the box's side, nearer than the diameter. The walls the belief does not hold are
// still in the mesh as ground. Ends are sampled as the disc-walk tests sample theirs, outside every
// grown held wall, the box's edge moved in by the radius, and every rect. The start's and goal's
// own triangles are not width-gated, so a narrow gap there is counted apart.
TEST(PathQuery, PartialBeliefWalksWhereItsHeldWallsLeaveRoom) {
	constexpr std::int64_t kRadius		= 300;
	int					   checked		= 0;
	int					   wideRefused	= 0;
	int					   narrowPassed = 0;
	int					   narrowAtAnEnd = 0;
	for (std::uint32_t seed = 0; seed < 400; ++seed) {
		std::mt19937					  rng(seed + 9000);
		const std::vector<Rect>			  rects = wallsAndPosts(rng);
		std::unordered_set<std::uint64_t> held;
		std::vector<Rect>				  heldWalls{{-1000, -1000, 0, 5000}, {6000, -1000, 7000, 5000}, {-1000, -1000, 7000, 0}, {-1000, 4000, 7000, 5000}};
		std::vector<Rect> grown{{-1000, -1000, kRadius, 5000}, {6000 - kRadius, -1000, 7000, 5000}, {-1000, -1000, 7000, kRadius}, {-1000, 4000 - kRadius, 7000, 5000}};
		for (std::size_t i = 0; i < rects.size(); ++i) {
			if (rng() % 2 == 0) {
				held.insert(40 + i);
				const Rect& r = rects[i];
				heldWalls.push_back(r);
				grown.push_back({r.x0 - kRadius, r.y0 - kRadius, r.x1 + kRadius, r.y1 + kRadius});
			}
		}
		const std::unordered_set<std::uint64_t> noOpenings;
		const NavMesh							every = buildRefereeMesh(rects, true);
		for (int pair = 0; pair < 30; ++pair) {
			const Vec2i64 a{between(rng, 1, 5999), between(rng, 1, 3999)};
			const Vec2i64 b{between(rng, 1, 5999), between(rng, 1, 3999)};
			auto		  inside = [](const std::vector<Rect>& in, const Vec2i64& p) {
				   return std::any_of(in.begin(), in.end(), [&](const Rect& r) { return p.x >= r.x0 && p.x <= r.x1 && p.y >= r.y0 && p.y <= r.y1; });
			};
			if (inside(grown, a) || inside(grown, b) || inside(rects, a) || inside(rects, b)) {
				continue;
			}
			++checked;
			const PathResult walk	 = pathThrough(every, a, b, kRadius, BeliefFilter{&held, &noOpenings});
			const bool		 walked	 = walk.reachable;
			const bool		 hasRoom = !std::isinf(refereeLength(grown, a, b));
			std::vector<std::array<Vec2i64, 3>> ends;
			for (const Vec2i64& p : {a, b}) {
				const NavTriangle& t = every.triangles[static_cast<std::size_t>(locateTriangle(every, p))];
				ends.push_back({every.vertices[t.v[0]], every.vertices[t.v[1]], every.vertices[t.v[2]]});
			}
			const Threads threads = walked ? threadsNarrowGap(walk.points, heldWalls, kRadius, ends) : Threads::None;
			wideRefused += (hasRoom && !walked) ? 1 : 0;
			narrowPassed += threads == Threads::NarrowGap ? 1 : 0;
			narrowAtAnEnd += threads == Threads::NarrowGapAtAnEnd ? 1 : 0;
		}
	}
	::testing::Test::RecordProperty("checked", checked);
	::testing::Test::RecordProperty("wideRefused", wideRefused);
	::testing::Test::RecordProperty("narrowPassed", narrowPassed);
	::testing::Test::RecordProperty("narrowAtAnEnd", narrowAtAnEnd);
	EXPECT_GT(checked, 4000);
	EXPECT_EQ(narrowPassed, 0);
	// Measured on these seeds: 3 ways through a gap at an end and 1 wide way refused. A margin of
	// one each lets a change elsewhere move a borderline case; more is a regression.
	EXPECT_LE(narrowAtAnEnd, 3 + 1) << narrowAtAnEnd << " ways through a gap in the start's or goal's own triangle";
	EXPECT_LE(wideRefused, 1 + 1) << wideRefused << " wide ways refused";
}

// Ground with no wall: the wall gate admits every pair from the stored all-walls width and reads
// nothing, so the truth routes exactly as a belief holding no wall, the stored gate alone.
TEST(PathQuery, WallFreeGroundIsJudgedByTheStoredWidthAlone) {
	int compared = 0;
	for (std::uint32_t seed = 0; seed < 100; ++seed) {
		std::mt19937							rng(seed + 9000);
		const NavMesh							m = buildRefereeMesh(wallsAndPosts(rng));
		const std::unordered_set<std::uint64_t> none;
		for (int pair = 0; pair < 20; ++pair) {
			const Vec2i64	 a{between(rng, 1, 5999), between(rng, 1, 3999)};
			const Vec2i64	 b{between(rng, 1, 5999), between(rng, 1, 3999)};
			const PathResult truth	= pathThrough(m, a, b, 300);
			const PathResult stored = pathThrough(m, a, b, 300, BeliefFilter{&none, &none});
			EXPECT_EQ(truth.reachable, stored.reachable) << "seed " << seed;
			EXPECT_EQ(truth.points, stored.points) << "seed " << seed;
			EXPECT_EQ(truth.work, stored.work) << "seed " << seed;
			EXPECT_EQ(truth.clearanceReads, 0) << "seed " << seed;
			++compared;
		}
	}
	EXPECT_EQ(compared, 2000);
}

// --- Searches run a slice at a time -----------------------------------------------

namespace {

	struct SearchRun {
		SearchProgress			  progress = SearchProgress::Running;
		PathResult				  result;
		std::int32_t			  goal		 = -1;
		std::int64_t			  expansions = 0;
		std::vector<std::int32_t> touched;
	};

	// The search run to its end in slices of `slice` work; each call may do one expansion
	// more, the goal it accepts.
	SearchRun runInSlices(const NavView& view, const SearchArgs& args, std::uint32_t slice) {
		SearchState	   search(args);
		SearchProgress progress = SearchProgress::Running;
		do {
			const std::int64_t expanded = search.expansions();
			const std::int64_t work = search.work();
			progress				  = search.step(view, slice);
			EXPECT_LE(search.expansions() - expanded, static_cast<std::int64_t>(slice) + 1);
			EXPECT_LE(search.work() - work, static_cast<std::int64_t>(slice) + 1);
		} while (progress == SearchProgress::Running);
		const std::span<const std::int32_t> touched = search.touchedTriangles();
		return {progress, search.result(), search.goalIndex(), search.expansions(), {touched.begin(), touched.end()}};
	}

	void expectSameRun(const SearchRun& a, const SearchRun& b, const std::string& what) {
		EXPECT_EQ(a.progress, b.progress) << what;
		EXPECT_EQ(a.result.points, b.result.points) << what;
		EXPECT_EQ(a.result.cost, b.result.cost) << what;
		EXPECT_EQ(a.result.nodesExpanded, b.result.nodesExpanded) << what;
		EXPECT_EQ(a.result.peakOpenSet, b.result.peakOpenSet) << what;
		EXPECT_EQ(a.result.portalsPulled, b.result.portalsPulled) << what;
		EXPECT_EQ(a.result.stretchesCompared, b.result.stretchesCompared) << what;
		EXPECT_EQ(a.goal, b.goal) << what;
		EXPECT_EQ(a.expansions, b.expansions) << what;
		EXPECT_EQ(a.touched, b.touched) << what;
	}

	SearchArgs argsFor(const Vec2i64& start, std::vector<Vec2i64> goals, std::int64_t radius, const BeliefFilter& belief = {},
					   std::uint32_t goalSidePhase = kGoalSidePhase) {
		return {start, std::move(goals), radius, copyBelief(belief), goalSidePhase};
	}

	// Rows of bricks across the way, each row over the gaps of the last: ways round them that bend at different corners
	// come to one edge together, three and more of them that no other beats.
	std::vector<Rect> brickRows() {
		std::mt19937	  rng(12);
		std::vector<Rect> out;
		for (std::int64_t row = 0; row < 8; ++row) {
			for (std::int64_t x = row % 2 == 0 ? 200 : 350; x + 80 < 6000; x += 300) {
				const std::int64_t left = x + static_cast<std::int64_t>(rng() % 10);
				const std::int64_t low = 500 + row * 350 + static_cast<std::int64_t>(rng() % 10);
				out.push_back({left, low, left + 50, low + 100});
			}
		}
		return out;
	}

	struct SearchCase {
		const NavMesh* mesh;
		SearchArgs	   args;
		std::string	   name;
	};

	// Searches over the fixtures above: found and exhausted, from the start only, from the
	// goal first, switching between them, nearest-of, round a row of obstacles, belief-gated,
	// through a gap between walls that the wall clearance passes or refuses, and through rows of
	// bricks, from open ground and from a brick's corner.
	std::vector<SearchCase> searchCases(
		const NavMesh& referee,
		const NavMesh& obstacleRow,
		const NavMesh& sealedRoom,
		const NavMesh& doorRoom,
		const NavMesh& wallGap,
		const NavMesh& bricks
	) {
		static const std::unordered_set<std::uint64_t> walls{kSegN, kSegS, kSegW, kSegE};
		static const std::unordered_set<std::uint64_t> door{kDoorOp};
		static const std::unordered_set<std::uint64_t> noDoors;
		static const std::unordered_set<std::uint64_t> westWall{kWestWall};
		static const std::unordered_set<std::uint64_t> bothWalls{kWestWall, kEastWall};
		std::vector<SearchCase>							out;
		const std::vector<Vec2i64>						points = refereePoints(24);
		for (std::size_t i = 0; i + 1 < points.size(); i += 2) {
			for (const std::uint32_t phase : {0U, 5U, kGoalSidePhase}) {
				for (const std::int64_t radius : {0, 300}) {
					out.push_back({&referee, argsFor(points[i], {points[i + 1]}, radius, {}, phase),
								   "referee pair " + std::to_string(i) + " phase " + std::to_string(phase) + " radius " + std::to_string(radius)});
				}
			}
			out.push_back({&referee, argsFor(points[i], {points[i + 1], {2600, 200}, {5400, 3000}, {300, 3700}}, 300), "nearest-of " + std::to_string(i)});
		}
		for (const std::uint32_t phase : {0U, 5U, kGoalSidePhase}) {
			out.push_back({&obstacleRow, argsFor({10100, 4000}, {{10100, 8000}}, 300, {}, phase), "row phase " + std::to_string(phase)});
			out.push_back({&sealedRoom, argsFor(kOutside, {kInside}, 0, BeliefFilter{&walls, &noDoors}, phase), "sealed room phase " + std::to_string(phase)});
			out.push_back({&doorRoom, argsFor(kOutside, {kInside}, 150, BeliefFilter{&walls, &door}, phase), "door room phase " + std::to_string(phase)});
			for (const std::int64_t radius : {150, 300}) {
				out.push_back({&wallGap, argsFor(belowWallGap(400), {aboveWallGap(400)}, radius, {}, phase),
							   "wall gap radius " + std::to_string(radius) + " phase " + std::to_string(phase)});
				out.push_back({&wallGap, argsFor(belowWallGap(400), {aboveWallGap(400)}, radius, BeliefFilter{&westWall, &noDoors}, phase),
							   "wall gap, west wall held, radius " + std::to_string(radius) + " phase " + std::to_string(phase)});
				out.push_back({&wallGap, argsFor(belowWallGap(400), {aboveWallGap(400)}, radius, BeliefFilter{&bothWalls, &noDoors}, phase),
							   "wall gap, both walls held, radius " + std::to_string(radius) + " phase " + std::to_string(phase)});
			}
			const Rect corner = brickRows()[2];
			for (const std::int64_t radius : {0, 100}) {
				const std::string how = " radius " + std::to_string(radius) + " phase " + std::to_string(phase);
				out.push_back({&bricks, argsFor({200, 200}, {{5800, 3800}}, radius, {}, phase), "bricks" + how});
				out.push_back({&bricks, argsFor({corner.x0, corner.y0}, {{5800, 3800}}, radius, {}, phase), "bricks from a corner" + how});
			}
		}
		return out;
	}

} // namespace

// A search run in slices of any size expands the same labels in the same order and
// answers the same, node for node, as one run to the end; with no goal-side phase that
// answer is pathThrough's.
TEST(PathQuerySearch,SlicesOfAnySizeGiveTheOneShotAnswer) {
	const NavMesh referee	 = buildRefereeMesh(refereeRects());
	const NavMesh obstacleRow		 = obstacleRowMesh(200);
	const NavMesh sealedRoom = buildNavMesh(buildBoxRoom(false));
	const NavMesh doorRoom	 = buildNavMesh(buildBoxRoom(true));
	const NavMesh wallGap	 = buildNavMesh(buildWallGap(400));
	const NavMesh bricks = buildRefereeMesh(brickRows());
	int			  switched	 = 0;
	for (const SearchCase& c : searchCases(referee, obstacleRow, sealedRoom, doorRoom, wallGap, bricks)) {
		const NavView	view = navView(*c.mesh);
		const SearchRun whole = runInSlices(view, c.args, kRunToEnd);
		for (const std::uint32_t slice : {1U, 7U, 1000U}) {
			expectSameRun(runInSlices(view, c.args, slice), whole, c.name + " in slices of " + std::to_string(slice));
		}
		if (c.args.goalSidePhase == 0 && c.args.goals.size() == 1) {
			const PathResult once = pathThrough(view, c.args.start, c.args.goals[0], c.args.agentRadiusMm);
			if (c.args.belief.truth) {
				EXPECT_EQ(once.points, whole.result.points) << c.name;
				EXPECT_EQ(once.nodesExpanded, whole.result.nodesExpanded) << c.name;
			}
		}
		switched += c.args.goalSidePhase == 5 && whole.expansions > 5 ? 1 : 0;
		// Restarted, it answers again as it did.
		SearchState search(c.args);
		search.step(view, 3);
		search.restart();
		search.step(view, kRunToEnd);
		EXPECT_EQ(search.result().points, whole.result.points) << c.name;
		EXPECT_EQ(search.expansions(), whole.expansions) << c.name;
	}
	EXPECT_GT(switched, 5) << "some searches must outrun the goal-side phase and switch to the start";
}

// A step does the work it is given and stops with no answer yet.
TEST(PathQuerySearch, AStepDoesTheWorkItIsGiven) {
	const NavMesh	 mesh = buildRefereeMesh(refereeRects());
	const NavView	 view = navView(mesh);
	const Vec2i64	 start{200, 200};
	const Vec2i64	 goal{5800, 3800};
	const PathResult whole = pathThrough(view, start, goal, 0);
	ASSERT_TRUE(whole.reachable);
	ASSERT_GT(whole.work, 5U);
	EXPECT_EQ(workOf(whole), static_cast<std::int64_t>(whole.work));
	EXPECT_GT(whole.portalsPulled, 0);
	EXPECT_GT(whole.stretchesCompared, 0);

	SearchState search(argsFor(start, {goal}, 0, {}, 0));
	EXPECT_EQ(search.step(view, 4), SearchProgress::Running);
	EXPECT_GE(search.work(), 4);
	EXPECT_LE(search.work(), 5);
	EXPECT_GT(search.expansions(), 0);
	EXPECT_LE(search.expansions(), 4);
	EXPECT_FALSE(search.result().reachable);
	EXPECT_EQ(search.result().nodesExpanded, search.expansions());
	EXPECT_EQ(search.step(view, whole.work - 4), SearchProgress::Found);
	EXPECT_EQ(search.work(), whole.work);
	EXPECT_EQ(search.result().points, whole.points);
}

// A goal sealed in a room the belief knows: from the goal the search runs dry at once;
// from the start alone it floods everything outside first.
TEST(PathQuerySearch,GoalSidePhaseFindsASealedGoalCheaply) {
	const NavMesh							m = buildNavMesh(buildBoxRoom(false));
	const std::unordered_set<std::uint64_t> walls{kSegN, kSegS, kSegW, kSegE};
	const std::unordered_set<std::uint64_t> noDoors;
	const NavView							view = navView(m);
	const SearchRun phase = runInSlices(view, argsFor(kOutside, {kInside}, 0, BeliefFilter{&walls, &noDoors}), kRunToEnd);
	const SearchRun ahead = runInSlices(view, argsFor(kOutside, {kInside}, 0, BeliefFilter{&walls, &noDoors}, 0), kRunToEnd);
	EXPECT_EQ(phase.progress, SearchProgress::Exhausted);
	EXPECT_FALSE(phase.result.reachable);
	EXPECT_EQ(ahead.progress, SearchProgress::Exhausted);
	EXPECT_LT(phase.expansions * 4, ahead.expansions);
	// Found from the goal side, the walk still runs from the start.
	const std::unordered_set<std::uint64_t> door{kDoorOp};
	const NavMesh							withDoor = buildNavMesh(buildBoxRoom(true));
	const SearchRun							in = runInSlices(navView(withDoor), argsFor(kOutside, {kInside}, 0, BeliefFilter{&walls, &door}), kRunToEnd);
	ASSERT_EQ(in.progress, SearchProgress::Found);
	EXPECT_EQ(in.result.points.front(), kOutside);
	EXPECT_EQ(in.result.points.back(), kInside);
	EXPECT_EQ(in.goal, 0);
}

// Nearest-of: the answer is the goal with the shortest walk, against the exact referee,
// not the one nearest in a straight line. Goals no walk reaches drop out.
TEST(PathQuerySearch,NearestOfReturnsTheGoalWithTheShortestWalk) {
	const NavMesh m	   = buildRefereeMesh(refereeRects());
	const NavView view = navView(m);
	// Under the slab: the goal just over it is nearer in a line, the one further down is
	// nearer on foot.
	const SearchRun slab = runInSlices(view, argsFor({2600, 1200}, {{2600, 1800}, {2600, 200}}, 0), kRunToEnd);
	ASSERT_EQ(slab.progress, SearchProgress::Found);
	EXPECT_EQ(slab.goal, 1);
	EXPECT_EQ(slab.result.points.back(), (Vec2i64{2600, 200}));
	// One of them is where he stands.
	const SearchRun here = runInSlices(view, argsFor({2600, 1200}, {{2600, 200}, {2600, 1200}}, 300), kRunToEnd);
	ASSERT_EQ(here.progress, SearchProgress::Found);
	EXPECT_EQ(here.goal, 1);
	EXPECT_EQ(here.result.points, (std::vector<Vec2i64>{{2600, 1200}, {2600, 1200}}));

	const std::vector<Vec2i64> points = refereePoints(120);
	int						   checked = 0;
	for (std::size_t i = 0; i + 5 < points.size(); i += 6) {
		const std::vector<Vec2i64> goals(points.begin() + static_cast<std::ptrdiff_t>(i + 1), points.begin() + static_cast<std::ptrdiff_t>(i + 6));
		std::vector<double>		   exact;
		for (const Vec2i64& g : goals) {
			exact.push_back(refereeLength(refereeRects(), points[i], g));
		}
		const double	shortest = *std::min_element(exact.begin(), exact.end());
		const SearchRun run		 = runInSlices(view, argsFor(points[i], goals, 0), 7);
		ASSERT_EQ(run.progress, SearchProgress::Found) << "start " << i;
		ASSERT_GE(run.goal, 0);
		EXPECT_EQ(run.result.points.back(), goals[static_cast<std::size_t>(run.goal)]);
		EXPECT_NEAR(walkLength(run.result), shortest, 4.0) << "start " << i;
		EXPECT_LE(exact[static_cast<std::size_t>(run.goal)], shortest + 8.0) << "start " << i;
		++checked;
	}
	EXPECT_EQ(checked, 20);

	// A goal inside a post stands on no ground: it drops out, and the other answers.
	const SearchRun dropped = runInSlices(view, argsFor({200, 200}, {{1400, 2600}, {5800, 200}}, 0), kRunToEnd);
	ASSERT_EQ(dropped.progress, SearchProgress::Found);
	EXPECT_EQ(dropped.goal, 1);
	const SearchRun none = runInSlices(view, argsFor({200, 200}, {{1400, 2600}, {2400, 3000}}, 0), kRunToEnd);
	EXPECT_EQ(none.progress, SearchProgress::Exhausted);
	EXPECT_EQ(none.goal, -1);
}

namespace {

	// Posts on a 20 x 12 m field.
	NavMesh postField() {
		NavMeshInput input;
		input.polygons.push_back({{{0, 0}, {20000, 0}, {20000, 12000}, {0, 12000}}, false, 1});
		for (std::int64_t x = 1500; x < 19000; x += 1700) {
			for (std::int64_t y = 1200; y < 11000; y += 1500) {
				const std::int64_t s = 300 + (x * 7 + y * 3) % 500;
				input.polygons.push_back({{{x, y}, {x + s, y}, {x + s, y + s}, {x, y + s}}, true, kObstacleTag});
			}
		}
		return buildNavMesh(input);
	}

} // namespace

// Two searches on one mesh at once, interleaved a few expansions at a time on one thread
// and run side by side on two, answer as each does alone: a search's state is its own.
TEST(PathQuerySearch,ReadersSharingOneMeshAnswerAsAlone) {
	const NavMesh		mesh = postField();
	const NavView		view = navView(mesh);
	const SearchArgs	a		= argsFor({500, 500}, {{19500, 11500}}, 300);
	const SearchArgs	b		= argsFor({19000, 600}, {{1000, 11000}, {10000, 6000}}, 150);
	const SearchRun		aloneA	= runInSlices(view, a, kRunToEnd);
	const SearchRun		aloneB	= runInSlices(view, b, kRunToEnd);
	ASSERT_EQ(aloneA.progress, SearchProgress::Found);
	ASSERT_EQ(aloneB.progress, SearchProgress::Found);

	SearchState first(a);
	SearchState second(b);
	while (first.progress() == SearchProgress::Running || second.progress() == SearchProgress::Running) {
		first.step(view, 3);
		second.step(view, 5);
	}
	EXPECT_EQ(first.result().points, aloneA.result.points);
	EXPECT_EQ(first.expansions(), aloneA.expansions);
	EXPECT_EQ(std::vector<std::int32_t>(first.touchedTriangles().begin(), first.touchedTriangles().end()), aloneA.touched);
	EXPECT_EQ(second.result().points, aloneB.result.points);
	EXPECT_EQ(second.result().cost, aloneB.result.cost);
	EXPECT_EQ(second.goalIndex(), aloneB.goal);
	EXPECT_EQ(std::vector<std::int32_t>(second.touchedTriangles().begin(), second.touchedTriangles().end()), aloneB.touched);

	std::array<std::vector<SearchRun>, 2> side;
	std::thread							  other([&] {
		  for (int i = 0; i < 20; ++i) {
			  side[1].push_back(runInSlices(view, b, 11));
		  }
	  });
	for (int i = 0; i < 20; ++i) {
		side[0].push_back(runInSlices(view, a, 13));
	}
	other.join();
	for (int i = 0; i < 20; ++i) {
		expectSameRun(side[0][static_cast<std::size_t>(i)], aloneA, "thread 0 run " + std::to_string(i));
		expectSameRun(side[1][static_cast<std::size_t>(i)], aloneB, "thread 1 run " + std::to_string(i));
	}
}

// The touched set holds every triangle the search read: wreck every triangle outside it
// (tags and widths), blocked and then open, and the search answers exactly as before.
TEST(PathQuerySearch,TouchedTrianglesAreAllItReads) {
	const NavMesh referee	 = buildRefereeMesh(refereeRects());
	const NavMesh obstacleRow		 = obstacleRowMesh(200);
	const NavMesh sealedRoom = buildNavMesh(buildBoxRoom(false));
	const NavMesh doorRoom	 = buildNavMesh(buildBoxRoom(true));
	const NavMesh wallGap	 = buildNavMesh(buildWallGap(400));
	int			  wrecked	 = 0;
	const NavMesh bricks = buildRefereeMesh(brickRows());
	for (const SearchCase& c : searchCases(referee, obstacleRow, sealedRoom, doorRoom, wallGap, bricks)) {
		const SearchRun run = runInSlices(navView(*c.mesh), c.args, kRunToEnd);
		const std::unordered_set<std::int32_t> touched(run.touched.begin(), run.touched.end());
		EXPECT_EQ(touched.size(), run.touched.size()) << c.name << ": each id once";
		for (const std::int64_t blocker : {std::int64_t{-77}, kNoBlocker, std::int64_t{77}}) {
			NavMesh wreck	 = *c.mesh;
			wreck.generation = nextMeshGeneration();
			for (std::int32_t t = 0; t < static_cast<std::int32_t>(wreck.triangles.size()); ++t) {
				if (touched.count(t) != 0) {
					continue;
				}
				NavTriangle& tri			 = wreck.triangles[static_cast<std::size_t>(t)];
				tri.faceBlocker				 = blocker;
				tri.faceOpening				 = kNoOpening;
				tri.edgePairWidthMm			 = {0, 0, 0};
				tri.edgePairWallWidthMm		 = {0, 0, 0};
				tri.edgePairWallWidthBlocker = {77, 77, 77};
				tri.wallWidthBlockerIsDoor	 = 0b111;
				tri.apexWallBlocker			 = {kNoBlocker, kNoBlocker, kNoBlocker};
				tri.edgeOpening				 = {kNoOpening, kNoOpening, kNoOpening};
				tri.edgeClearWidthMm		 = {0, 0, 0};
				++wrecked;
			}
			const std::string how = blocker == kNoBlocker ? " opened" : (blocker > 0 ? " walled" : " blocked");
			expectSameRun(runInSlices(navView(wreck), c.args, 7), run, c.name + how);
		}
	}
	EXPECT_GT(wrecked, 1000) << "the searches must leave most of the meshes unread for the test to bind";
}

// A triangle only the wall-clearance width search reads is in the touched set, so a patch there
// restarts the search. The 400 mm slot of slotLayout, too narrow for the disc, with a post
// below its mouth and a short wall inside it that the memory has not seen, so the stored
// all-walls width at the mouth is set by a wall the memory does not hold. Under truth that
// width refuses the mouth with no search; a memory of the two long walls measures the mouth,
// and the slot triangles that measurement reads are touched though the walk never expands
// into or beside them.
TEST(PathQuerySearch, WidthSearchReadsAreTouched) {
	constexpr std::int64_t kUnseenWall = 12;
	NavMeshInput		   in		   = slotLayout();
	in.polygons.push_back(water({{1990, 480}, {2010, 480}, {2010, 500}, {1990, 500}}, -3));
	in.polygons.push_back(blocked({{1990, 950}, {2010, 950}, {2010, 970}, {1990, 970}}, kUnseenWall));
	const NavMesh							m = buildNavMesh(in);
	const std::unordered_set<std::uint64_t> walls = knowing({kWestWall, kEastWall});
	const std::unordered_set<std::uint64_t> noOpenings;
	SearchState truth(argsFor({1000, 400}, {{3800, 1950}}, 220));
	SearchState memory(argsFor({1000, 400}, {{3800, 1950}}, 220, BeliefFilter{&walls, &noOpenings}, 0));
	ASSERT_EQ(truth.step(navView(m), kRunToEnd), SearchProgress::Exhausted);
	ASSERT_EQ(memory.step(navView(m), kRunToEnd), SearchProgress::Exhausted);
	EXPECT_EQ(truth.result().clearanceReads, 0);
	EXPECT_GT(memory.result().clearanceReads, 0);
	int readOnlyByTheWidthSearch = 0;
	for (const std::int32_t t : memory.touchedTriangles()) {
		bool inSlot = true;
		for (const std::uint32_t v : m.triangles[static_cast<std::size_t>(t)].v) {
			inSlot = inSlot && m.vertices[v].y >= 900 && m.vertices[v].x >= 1800 && m.vertices[v].x <= 2200;
		}
		if (inSlot && !truth.touches(t)) {
			++readOnlyByTheWidthSearch;
		}
	}
	EXPECT_GT(readOnlyByTheWidthSearch, 0);
}

namespace {

	// A pen open only on the side away from the start, filled with posts: from a goal
	// inside it by its closed side, a search must cross much of the pen to get out.
	NavMesh postedPen() {
		NavMeshInput input;
		auto		  solid = [&](std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1) {
			 input.polygons.push_back({{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, true, kObstacleTag});
		};
		input.polygons.push_back({{{0, 0}, {120000, 0}, {120000, 120000}, {0, 120000}}, false, 1});
		solid(40000, 20000, 40500, 100000);
		solid(40000, 20000, 100000, 20500);
		solid(40000, 99500, 100000, 100000);
		for (std::int64_t x = 42000; x < 98000; x += 1500) {
			for (std::int64_t y = 22000; y < 98000; y += 1500) {
				solid(x, y, x + 400, y + 400);
			}
		}
		return buildNavMesh(input);
	}

} // namespace

// At the default phase length, a goal whose side runs neither dry nor into the start
// within it: the search switches to the start side and answers as a start-only search.
TEST(PathQuerySearch,GoalSidePhaseSwitchesAtItsDefaultLength) {
	const NavMesh		mesh  = postedPen();
	const NavView		view  = navView(mesh);
	const Vec2i64		start{5000, 60000};
	const Vec2i64		goal{41500, 60000};
	const SearchRun		phase = runInSlices(view, argsFor(start, {goal}, 300), kRunToEnd);
	const SearchRun		ahead = runInSlices(view, argsFor(start, {goal}, 300, {}, 0), kRunToEnd);
	ASSERT_EQ(phase.progress, SearchProgress::Found);
	ASSERT_EQ(ahead.progress, SearchProgress::Found);
	EXPECT_GT(phase.expansions, static_cast<std::int64_t>(kGoalSidePhase)) << "the goal side neither ran dry nor met the start";
	EXPECT_EQ(phase.result.points.front(), start);
	EXPECT_EQ(phase.result.points.back(), goal);
	EXPECT_NEAR(walkLength(phase.result), walkLength(ahead.result), 2.0);
	expectSameRun(runInSlices(view, argsFor(start, {goal}, 300), 7), phase, "pen in slices of 7");
}

// More triangles round one vertex than any fixed count: a disc of ground with a narrow
// notch cut down to its centre, so the centre is a corner of the outline that every rim
// point meets. A disc passing above the notch walks straight on, and the touched set
// holds the whole fan.
TEST(PathQuerySearch,HighDegreeVertexWalksItsWholeFan) {
	constexpr int		 kSlices = 300;
	constexpr int		 kNotch	 = kSlices * 3 / 4; // the rim point straight below the centre
	std::vector<Vec2i64> outline{{0, 0}};
	for (int step = 1; step < kSlices; ++step) {
		const int	 k	  = (kNotch + step) % kSlices;
		const double turn = 2.0 * 3.14159265358979323846 * k / kSlices;
		outline.push_back({std::llround(100000.0 * std::cos(turn)), std::llround(100000.0 * std::sin(turn))});
	}
	const NavMesh			  mesh = buildNavMesh({.polygons = {{outline, false, 1}}, .doors = {}});
	const NavView			  view = navView(mesh);
	std::vector<std::int32_t> fan;
	for (std::int32_t t = 0; t < view.triangleSlots(); ++t) {
		if (!view.isLive(t)) {
			continue;
		}
		for (const std::uint32_t v : view.triangle(t).v) {
			if (view.vertex(v) == Vec2i64{0, 0}) {
				fan.push_back(t);
			}
		}
	}
	ASSERT_GT(fan.size(), 256U);
	const Vec2i64	start{-50000, 400};
	const Vec2i64	goal{50000, 400};
	const SearchRun run = runInSlices(view, argsFor(start, {goal}, 300, {}, 0), kRunToEnd);
	ASSERT_EQ(run.progress, SearchProgress::Found);
	EXPECT_EQ(run.result.points, (std::vector<Vec2i64>{start, goal})) << "the notch's corner is below the disc's way";
	const std::unordered_set<std::int32_t> touched(run.touched.begin(), run.touched.end());
	for (const std::int32_t t : fan) {
		EXPECT_EQ(touched.count(t), 1U) << "fan triangle " << t;
	}
}

// --- A walk keeps the disc's radius from the corners it passes ---------------------

namespace {

	constexpr double kColonistRadius = 300.0;
	constexpr double kShortAllowed = 0.03 * kColonistRadius + 1.0; // the chords of an arc, and rounding to the millimetre

	void expectClearWalk(const Scatter& ground, const Vec2i64& start, const Vec2i64& goal, const std::string& what) {
		const NavMesh	 mesh = buildNavMesh(ground.input());
		const PathResult walk = pathThrough(mesh, start, goal, 300);
		ASSERT_TRUE(walk.reachable) << what;
		EXPECT_EQ(walk.points.front(), start) << what;
		EXPECT_EQ(walk.points.back(), goal) << what;
		EXPECT_LE(ground.mostShort(walk.points, kColonistRadius), kShortAllowed) << what;
		EXPECT_FALSE(ground.isCrossedBy(walk.points)) << what;
		const PathResult back = pathThrough(mesh, goal, start, 300);
		ASSERT_TRUE(back.reachable) << what << ", back";
		EXPECT_FALSE(ground.isCrossedBy(back.points)) << what << ", back";
		EXPECT_LE(ground.mostShort(back.points, kColonistRadius), kShortAllowed) << what << ", back";
	}

} // namespace

TEST(PathQuery, WalksKeepTheRadiusFromCorners) {
	std::mt19937 random(7);
	int			 found = 0;
	double		 length = 0.0;
	double		 searched = 0.0;
	for (const std::size_t most : {45U, 12U}) {
		for (const bool areBoxes : {true, false}) {
			for (int field = 0; field < 4; ++field) {
				const Scatter ground = scatter(random, most, areBoxes);
				const NavMesh mesh = buildNavMesh(ground.input());
				for (int route = 0; route < 25; ++route) {
					const Vec2i64	  start = ground.clearSpot(random);
					const Vec2i64	  goal = ground.clearSpot(random);
					const PathResult  walk = pathThrough(mesh, start, goal, 300);
					const std::string what = std::to_string(start.x) + ", " + std::to_string(start.y) + " to " + std::to_string(goal.x) + ", " + std::to_string(goal.y);
					if (!walk.reachable) {
						continue; // in a pocket whose ways out are all too narrow
					}
					++found;
					EXPECT_LE(ground.mostShort(walk.points, kColonistRadius), kShortAllowed) << what;
					EXPECT_FALSE(ground.isCrossedBy(walk.points)) << what;
					EXPECT_EQ(pathThrough(mesh, start, goal, 300).points, walk.points) << what;
					// What the search compared goals by is the length with the corners cut.
					EXPECT_LE(walkLength(walk), 1.04 * walk.cost) << what;
					length += walkLength(walk);
					searched += walk.cost;
				}
			}
		}
	}
	EXPECT_GT(found, 380);
	EXPECT_LE(length, 1.005 * searched);
}

TEST(PathQuery, WalksGoRoundEachKindOfCornerAtTheRadius) {
	const std::vector<Vec2i64> box{{9000, 9000}, {11000, 9000}, {11000, 11000}, {9000, 11000}};
	const std::vector<Vec2i64> tree{{10185, 10077}, {10077, 10185}, {9923, 10185}, {9815, 10077}, {9815, 9923}, {9923, 9815}, {10077, 9815}, {10185, 9923}};
	expectClearWalk({{box}}, {8000, 10500}, {10500, 8000}, "a box's corner");
	expectClearWalk({{box}}, {8600, 12000}, {11400, 12000}, "past a box");
	expectClearWalk({{tree}}, {9000, 10000}, {11000, 10010}, "a tree");
	// 100 mm apart, so a walk round one is round the other as well.
	expectClearWalk({{box, {{11100, 8800}, {11700, 8900}, {11600, 9500}}}}, {8000, 9400}, {12500, 9400}, "circles that overlap");
	// A door 900 mm wide in a wall across the ground, crossed aslant.
	expectClearWalk(
		{{{{100, 9900}, {9550, 9900}, {9550, 10100}, {100, 10100}}, {{10450, 9900}, {19900, 9900}, {19900, 10100}, {10450, 10100}}}},
		{5000, 9500}, {15000, 10500}, "a door"
	);

	// A walk from or to a place nearer a corner than the radius comes no nearer to it than that place.
	const Scatter	 ground{{box}};
	const NavMesh	 mesh = buildNavMesh(ground.input());
	const Vec2i64	 near{8900, 8950};
	const Vec2i64	 far{10800, 8000};
	const double	 away = kColonistRadius - distanceToSegment(near, box[0], box[0] + Vec2i64{1, 0});
	const PathResult out = pathThrough(mesh, near, far, 300);
	const PathResult in = pathThrough(mesh, far, near, 300);
	ASSERT_TRUE(out.reachable && in.reachable);
	EXPECT_LE(ground.mostShort(out.points, kColonistRadius), away + kShortAllowed);
	EXPECT_LE(ground.mostShort(in.points, kColonistRadius), away + kShortAllowed);
	EXPECT_FALSE(ground.isCrossedBy(out.points));

	// Start and goal in one triangle, and the straight way between them past its corner.
	const Vec2i64 one{9500, 8300};
	const Vec2i64 other{8300, 9500};
	const Vec2i64 beside{8760, 8750};
	const Vec2i64 past{9900, 8700};
	ASSERT_EQ(locateTriangle(mesh, beside), locateTriangle(mesh, past));
	expectClearWalk(ground, one, other, "across a corner");
	expectClearWalk(ground, beside, past, "in one triangle");
}

// Rooms of slightly crooked walls and posts, some of them unknown to the walker.
// How far a leg runs more than a rounding inside a ring with no hollows, through its corners or its sides.
static double lengthInside(const std::vector<Vec2i64>& ring, const Vec2i64& from, const Vec2i64& to) {
	const auto between = [](const Vec2i64& one, const Vec2i64& other) {
		return Vec2d{static_cast<double>(other.x - one.x), static_cast<double>(other.y - one.y)};
	};
	double turn = 0.0;
	for (std::size_t i = 0; i < ring.size(); ++i) {
		const Vec2d one = between(ring[0], ring[i]);
		const Vec2d other = between(ring[0], ring[(i + 1) % ring.size()]);
		turn += one.x * other.y - one.y * other.x;
	}
	double first = 0.0;
	double last = 1.0;
	for (std::size_t i = 0; i < ring.size(); ++i) {
		const Vec2d	 side = between(ring[i], ring[(i + 1) % ring.size()]);
		const double length = std::hypot(side.x, side.y) * (turn > 0.0 ? 1.0 : -1.0);
		const auto	 depthOf = [&](const Vec2i64& spot) {
			  const Vec2d arm = between(ring[i], spot);
			  return (side.x * arm.y - side.y * arm.x) / length - 1.0;
		};
		const double start = depthOf(from);
		const double end = depthOf(to);
		if (start < 0.0 && end < 0.0) {
			return 0.0;
		}
		if (start < 0.0) {
			first = std::max(first, start / (start - end));
		} else if (end < 0.0) {
			last = std::min(last, start / (start - end));
		}
	}
	return std::max(0.0, last - first) * std::hypot(static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y));
}

TEST(PathQuery, WalksInCrampedRoomsCrossNoWall) {
	int found = 0;
	// The numbered ones have starts and goals in gaps too narrow for the disc, at the ends of walls.
	for (const std::uint32_t seed : {0U, 1U, 2U, 3U, 4U, 5U, 7U, 41U, 94U, 104U, 109U, 120U, 131U, 137U, 202U, 222U, 226U, 269U, 331U, 383U}) {
		std::mt19937		 random(seed);
		const bool			 isPartlyKnown = seed % 2 == 1;
		NavMeshInput		 input = isPartlyKnown ? refereeInput(wallsAndPosts(random), true) : refereeInput(wallAndPosts(random));
		const auto			 nudge = [&] { return between(random, -30, 30); };
		for (NavInputPolygon& polygon : input.polygons) {
			for (Vec2i64& corner : polygon.ring) {
				const std::int64_t aside = nudge();
				corner = corner + Vec2i64{aside, nudge()};
			}
		}
		const NavMesh							mesh = buildNavMesh(input);
		std::unordered_set<std::uint64_t>		held;
		const std::unordered_set<std::uint64_t> noOpenings;
		for (const NavInputPolygon& polygon : input.polygons) {
			if (random() % 2 != 0) {
				held.insert(static_cast<std::uint64_t>(polygon.provenanceId));
			}
		}
		const BeliefFilter belief = isPartlyKnown ? BeliefFilter{&held, &noOpenings} : BeliefFilter{};
		for (int route = 0; route < 30; ++route) {
			std::array<std::int64_t, 4> ends{};
			for (std::size_t i = 0; i < ends.size(); ++i) {
				ends[i] = between(random, 1, i % 2 == 0 ? 5999 : 3999);
			}
			for (const std::int64_t radius : {150, 300, 450}) {
				const PathResult walk = pathThrough(mesh, {ends[0], ends[1]}, {ends[2], ends[3]}, radius, belief);
				found += walk.reachable ? 1 : 0;
				for (const NavInputPolygon& polygon : input.polygons) {
					const bool isWall = polygon.blocked && (!isPartlyKnown || held.contains(static_cast<std::uint64_t>(polygon.provenanceId)));
					for (std::size_t leg = 0; isWall && leg + 1 < walk.points.size(); ++leg) {
						EXPECT_EQ(lengthInside(polygon.ring, walk.points[leg], walk.points[leg + 1]), 0.0)
							<< "seed " << seed << " route " << route << " radius " << radius;
					}
				}
			}
		}
	}
	EXPECT_GT(found, 1200);
}

// Most of a turn round the tip of a wedge, from one of its faces to the other.
TEST(PathQuery, AWalkGoesRoundATip) {
	NavMeshInput in;
	in.polygons.push_back(border({{-10000, -10000}, {10000, -10000}, {10000, 10000}, {-10000, 10000}}));
	const std::vector<Vec2i64> wedge{{0, 0}, {-5000, 437}, {-5000, -437}};
	in.polygons.push_back(blocked(wedge, 7));
	const NavMesh mesh = buildNavMesh(in);
	for (const std::int64_t back : {320, 500, 2000}) {
		for (const std::int64_t side : {1, -1}) {
			const std::int64_t aside = back * 437 / 5000 + 2;
			const Vec2i64	   start{-back, side * aside};
			const Vec2i64	   goal{-back, -side * aside};
			const PathResult   walk = pathThrough(mesh, start, goal, 300);
			ASSERT_TRUE(walk.reachable);
			double nearest = kColonistRadius;
			for (std::size_t leg = 0; leg + 1 < walk.points.size(); ++leg) {
				EXPECT_EQ(lengthInside(wedge, walk.points[leg], walk.points[leg + 1]), 0.0) << back;
				nearest = std::min(nearest, distanceToSegment({0, 0}, walk.points[leg], walk.points[leg + 1]));
			}
			EXPECT_GE(nearest, kColonistRadius - kShortAllowed) << back;
		}
	}
}

// The same to the bit whichever compiler built it.
TEST(PathQuery, WalksAreWrittenTheSameEverywhere) {
	const Scatter	 ground{{{{9000, 9000}, {11000, 9000}, {11000, 11000}, {9000, 11000}}, {{12000, 7000}, {12800, 7300}, {12500, 8100}, {11700, 7800}}}};
	const NavMesh	 mesh = buildNavMesh(ground.input());
	const PathResult round = pathThrough(mesh, {8000, 10500}, {11517, 10503}, 300);
	const PathResult between = pathThrough(mesh, {10000, 8700}, {12900, 8000}, 300);
	EXPECT_EQ(round.points, (std::vector<Vec2i64>{{8000, 10500}, {8799, 11222}, {8917, 11288}, {9000, 11300}, {11000, 11300}, {11132, 11270}, {11236, 11185}, {11279, 11109}, {11517, 10503}}));
	EXPECT_EQ(between.points, (std::vector<Vec2i64>{{10000, 8700}, {12535, 8398}, {12662, 8352}, {12757, 8255}, {12762, 8247}, {12900, 8000}}));
}

// The gap between a box and the edge of the ground, 446 mm, which only a start's or a goal's triangle lets a disc of
// 600 through: the walk goes through its middle.
TEST(PathQuery, AWalkGoesThroughTheMiddleOfATooNarrowGap) {
	std::vector<Vec2i64> rects{{4000, 446}, {8000, 446}, {8000, 6000}, {4000, 6000}};
	NavMeshInput		 in;
	in.polygons.push_back(border({{0, 0}, {12000, 0}, {12000, 8000}, {0, 8000}}));
	in.polygons.push_back(blocked(rects, 7));
	const PathResult walk = pathThrough(buildNavMesh(in), {3900, 350}, {6000, 223}, 300);
	ASSERT_TRUE(walk.reachable);
	EXPECT_FALSE(pathHitsRing(walk, rects));
	for (const Vec2i64& spot : walk.points) {
		EXPECT_GT(spot.y, 100) << spot.x;
		EXPECT_LT(spot.y, 400) << spot.x;
	}
}
