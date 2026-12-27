#include "FlatNavMesh.h"
#include "../core/Int128.h"
#include "../core/Vec2i64.h"
#include "../predicates/Predicates.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>
#include <gtest/gtest.h>

// The flat mesh other tests compare the game's with. The game's own is tested in globe/PatchableMesh.test.cpp.

using namespace geometry;
using namespace geometry::nav;

namespace {

	using Tri = std::array<std::uint32_t, 3>;

	// Doubled signed area of a triangle (CCW positive), exact in 128-bit.
	Int128 triArea2(const std::vector<Vec2i64>& v, const Tri& t) {
		return cross(v[t[1]] - v[t[0]], v[t[2]] - v[t[0]]);
	}

	Int128 totalArea2(const NavMesh& m) {
		Int128 acc(0);
		for (const NavTriangle& t : m.triangles) {
			acc = acc + triArea2(m.vertices, t.v);
		}
		return acc;
	}

	bool allCcw(const NavMesh& m) {
		for (const NavTriangle& t : m.triangles) {
			if (orientation(m.vertices[t.v[0]], m.vertices[t.v[1]], m.vertices[t.v[2]]) !=
				Orientation::CounterClockwise) {
				return false;
			}
		}
		return true;
	}

	// Floored integer centroid; strictly interior for the well-shaped triangles
	// these tests produce.
	Vec2i64 centroid(const std::vector<Vec2i64>& v, const Tri& t) {
		return {(v[t[0]].x + v[t[1]].x + v[t[2]].x) / 3, (v[t[0]].y + v[t[1]].y + v[t[2]].y) / 3};
	}

	// Every triangle edge maps to its owning triangles. Manifold = every edge is
	// owned by either one (boundary) or two (interior) triangles, never more.
	bool isEdgeManifold(const NavMesh& m) {
		std::map<std::pair<std::uint32_t, std::uint32_t>, int> count;
		for (const NavTriangle& t : m.triangles) {
			for (int e = 0; e < 3; ++e) {
				std::uint32_t a = t.v[e];
				std::uint32_t b = t.v[(e + 1) % 3];
				if (a > b) {
					std::swap(a, b);
				}
				++count[{a, b}];
			}
		}
		for (const auto& kv : count) {
			if (kv.second > 2) {
				return false;
			}
		}
		return true;
	}

	// Cross-check the stored neighbor[] against a freshly hashed edge map: an edge
	// shared by two triangles must record each as the other's neighbor; a boundary
	// edge must record -1.
	bool neighborsConsistent(const NavMesh& m) {
		std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<std::pair<std::int32_t, int>>> owners;
		for (std::int32_t ti = 0; ti < static_cast<std::int32_t>(m.triangles.size()); ++ti) {
			const NavTriangle& t = m.triangles[ti];
			for (int e = 0; e < 3; ++e) {
				std::uint32_t a = t.v[e];
				std::uint32_t b = t.v[(e + 1) % 3];
				if (a > b) {
					std::swap(a, b);
				}
				owners[{a, b}].push_back({ti, e});
			}
		}
		for (std::int32_t ti = 0; ti < static_cast<std::int32_t>(m.triangles.size()); ++ti) {
			const NavTriangle& t = m.triangles[ti];
			for (int e = 0; e < 3; ++e) {
				std::uint32_t a = t.v[e];
				std::uint32_t b = t.v[(e + 1) % 3];
				if (a > b) {
					std::swap(a, b);
				}
				const auto& list = owners[{a, b}];
				if (list.size() == 1) {
					if (t.neighbor[e] != -1) {
						return false;
					}
				} else if (list.size() == 2) {
					std::int32_t other = (list[0].first == ti) ? list[1].first : list[0].first;
					if (t.neighbor[e] != other) {
						return false;
					}
				}
			}
		}
		return true;
	}

	NavInputPolygon border(std::vector<Vec2i64> ring) {
		return {std::move(ring), false, 1};
	}

	NavInputPolygon blocked(std::vector<Vec2i64> ring, std::int64_t id) {
		return {std::move(ring), true, id};
	}

	std::vector<Vec2i64> square(std::int64_t x0, std::int64_t y0, std::int64_t side) {
		return {{x0, y0}, {x0 + side, y0}, {x0 + side, y0 + side}, {x0, y0 + side}};
	}

	bool isCkBlocked(std::int64_t b) {
		return b < 0 && b != kNoBlocker;
	}

	// Is edge e of triangle ti an obstacle edge (one incident face common-knowledge
	// blocked, the other not, outside the mesh counting as blocked)? Mirrors
	// isObstacleEdge (CorridorWidth.h).
	bool obstacleEdge(const NavMesh& m, std::int32_t ti, int e) {
		bool		 self  = isCkBlocked(m.triangles[ti].faceBlocker);
		std::int32_t nb	   = m.triangles[ti].neighbor[e];
		bool		 other = nb < 0 || isCkBlocked(m.triangles[nb].faceBlocker);
		return self != other;
	}

	// Smallest finite edge-pair width over genuinely TRAVERSABLE squeezes: a floor
	// triangle apex whose two incident edges are both non-obstacle (the agent can
	// enter one and leave the other). This excludes edge pairs that abut an obstacle
	// face -- those widths are computed but never gate a real crossing (the A* never
	// exits into a blocked face), so they would otherwise pollute the minimum.
	std::int64_t minTraversableWidth(const NavMesh& m) {
		std::int64_t best = kUnconstrainedWidth;
		for (std::int32_t ti = 0; ti < static_cast<std::int32_t>(m.triangles.size()); ++ti) {
			const NavTriangle& t = m.triangles[ti];
			if (t.faceBlocker != kNoBlocker) {
				continue; // floor only
			}
			for (int apex = 0; apex < 3; ++apex) {
				// Edges incident to vertex v[apex] are edge `apex` and edge `(apex+2)%3`.
				if (obstacleEdge(m, ti, apex) || obstacleEdge(m, ti, (apex + 2) % 3)) {
					continue; // squeeze abuts an obstacle face: not a real crossing
				}
				if (t.edgePairWidthMm[apex] < best) {
					best = t.edgePairWidthMm[apex];
				}
			}
		}
		return best;
	}

	Int128 ringArea2Abs(const std::vector<Vec2i64>& ring) {
		Int128 acc(0);
		for (std::size_t i = 0; i < ring.size(); ++i) {
			acc = acc + cross(ring[i], ring[(i + 1) % ring.size()]);
		}
		return acc.sign() < 0 ? Int128(0) - acc : acc;
	}

	// The documented classification, read straight off the input rings: inside any
	// solid blocked ring is blocked; otherwise an odd number of hole-capable rings
	// containing the point makes it water. Bounding boxes keep the dump sweeps cheap
	// in the unoptimized test build.
	class RingOracle {
	  public:
		explicit RingOracle(const NavMeshInput& in) {
			for (const NavInputPolygon& poly : in.polygons) {
				if (poly.ring.size() < 3) {
					continue;
				}
				Ring r{&poly, poly.ring.front(), poly.ring.front()};
				for (const Vec2i64& v : poly.ring) {
					r.lo = {std::min(r.lo.x, v.x), std::min(r.lo.y, v.y)};
					r.hi = {std::max(r.hi.x, v.x), std::max(r.hi.y, v.y)};
				}
				rings.push_back(r);
			}
		}

		bool insideBorder(const Vec2i64& p) const {
			for (const Ring& r : rings) {
				if (!r.poly->blocked && inBox(r, p, 0) && pointInPolygon(p, r.poly->ring) == PointInPolygon::Inside) {
					return true;
				}
			}
			return false;
		}

		bool blocked(const Vec2i64& p) const {
			int waterDepth = 0;
			for (const Ring& r : rings) {
				if (!r.poly->blocked || !inBox(r, p, 0) || pointInPolygon(p, r.poly->ring) != PointInPolygon::Inside) {
					continue;
				}
				if (!r.poly->holeCapable) {
					return true;
				}
				++waterDepth;
			}
			return waterDepth % 2 == 1;
		}

		// Within `mm` of any ring edge, where the arrangement may have snapped a crossing
		// off its input edges (by at most half a millimetre).
		bool nearEdge(const Vec2i64& p, std::int64_t mm) const {
			for (const Ring& r : rings) {
				if (!inBox(r, p, mm)) {
					continue;
				}
				const std::vector<Vec2i64>& ring = r.poly->ring;
				for (std::size_t i = 0; i < ring.size(); ++i) {
					if (withinDistanceOfSegment(p, ring[i], ring[(i + 1) % ring.size()], mm)) {
						return true;
					}
				}
			}
			return false;
		}

	  private:
		struct Ring {
			const NavInputPolygon* poly = nullptr;
			Vec2i64				   lo;
			Vec2i64				   hi;
		};

		static bool inBox(const Ring& r, const Vec2i64& p, std::int64_t pad) {
			return p.x >= r.lo.x - pad && p.x <= r.hi.x + pad && p.y >= r.lo.y - pad && p.y <= r.hi.y + pad;
		}

		std::vector<Ring> rings;
	};

	struct OracleSweep {
		int			checked	   = 0;
		int			uncovered  = 0;
		int			mismatched = 0;
		std::string examples;
	};

	// Samples a lattice over the borders' bounding box at `stepMm` from its
	// low corner (offset by half a step and a few mm), keeping points strictly inside a border and clear of every
	// ring edge. Each must land on a triangle whose terrain tag matches the oracle.
	OracleSweep sweepAgainstOracle(const NavMeshInput& in, const NavMesh& m, std::int64_t stepMm) {
		static constexpr std::int64_t kClearMm = 2;
		const RingOracle			  oracle(in);
		Vec2i64						  lo{INT64_MAX, INT64_MAX};
		Vec2i64						  hi{INT64_MIN, INT64_MIN};
		for (const NavInputPolygon& poly : in.polygons) {
			if (poly.blocked) {
				continue;
			}
			for (const Vec2i64& v : poly.ring) {
				lo = {std::min(lo.x, v.x), std::min(lo.y, v.y)};
				hi = {std::max(hi.x, v.x), std::max(hi.y, v.y)};
			}
		}
		OracleSweep s;
		int			reported = 0;
		auto		note	 = [&](const Vec2i64& p, const char* what) {
			   if (reported++ < 8) {
				   s.examples += std::string(what) + " (" + std::to_string(p.x) + ", " + std::to_string(p.y) + ") ";
			   }
		};
		for (std::int64_t y = lo.y + stepMm / 2 + 3; y < hi.y; y += stepMm) {
			for (std::int64_t x = lo.x + stepMm / 2 + 7; x < hi.x; x += stepMm) {
				const Vec2i64 p{x, y};
				if (!oracle.insideBorder(p) || oracle.nearEdge(p, kClearMm)) {
					continue;
				}
				++s.checked;
				const std::int32_t t = locateTriangle(m, p);
				if (t < 0) {
					++s.uncovered;
					note(p, "uncovered");
				} else {
					const bool meshWalkable	  = terrainTraversable(m.triangles[static_cast<std::size_t>(t)]);
					const bool oracleWalkable = !oracle.blocked(p);
					if (meshWalkable != oracleWalkable) {
						++s.mismatched;
						note(p, meshWalkable ? "walkable-but-blocked" : "blocked-but-walkable");
					}
				}
			}
		}
		return s;
	}

	// The whole border (and nothing outside it) is triangulated into a consistent CCW
	// manifold, and a lattice sweep finds no uncovered or mistagged point.
	void expectWholeBorderTriangulated(const NavMeshInput& in, const NavMesh& m, std::int64_t stepMm) {
		ASSERT_FALSE(m.triangles.empty());
		EXPECT_TRUE(allCcw(m));
		EXPECT_TRUE(isEdgeManifold(m));
		EXPECT_TRUE(neighborsConsistent(m));
		Int128 borderArea2(0);
		for (const NavInputPolygon& poly : in.polygons) {
			if (!poly.blocked) {
				borderArea2 = borderArea2 + ringArea2Abs(poly.ring);
			}
		}
		EXPECT_TRUE(totalArea2(m) == borderArea2) << "the triangles must tile the border exactly, nothing dropped";

		const OracleSweep s = sweepAgainstOracle(in, m, stepMm);
		EXPECT_GT(s.checked, 0);
		EXPECT_EQ(s.uncovered, 0) << s.uncovered << " of " << s.checked << " points on no triangle: " << s.examples;
		EXPECT_EQ(s.mismatched, 0) << s.mismatched << " of " << s.checked << " points mistagged: " << s.examples;
	}

} // namespace

TEST(NavMesh, CorridorWidthMatchesGapDistance) {
	// A full-width water band with a single 400 mm gap (x in [1800,2200]). The
	// tightest floor corridor width must be exactly that gap distance, measured as
	// the distance between the two gap-facing obstacle edges, not an edge length.
	NavMeshInput in;
	in.polygons.push_back(border({{0, 0}, {4000, 0}, {4000, 2000}, {0, 2000}}));
	in.polygons.push_back(blocked({{0, 900}, {1800, 900}, {1800, 1100}, {0, 1100}}, -10));
	in.polygons.push_back(blocked({{2200, 900}, {4000, 900}, {4000, 1100}, {2200, 1100}}, -11));

	NavMesh m = buildNavMesh(in);
	ASSERT_FALSE(m.triangles.empty());
	EXPECT_EQ(minTraversableWidth(m), 400) << "tightest traversable corridor width must equal the 400 mm gap";

	// Open floor below the band, between the mesh edge at y = 0 and the band from y = 900,
	// has no squeeze tighter than those 900 mm however long its triangles' edges.
	int checked = 0;
	for (std::int32_t ti = 0; ti < static_cast<std::int32_t>(m.triangles.size()); ++ti) {
		const NavTriangle& t = m.triangles[static_cast<std::size_t>(ti)];
		if (t.faceBlocker != kNoBlocker || centroid(m.vertices, t.v).y >= 400) {
			continue;
		}
		for (int a = 0; a < 3; ++a) {
			if (!obstacleEdge(m, ti, a) && !obstacleEdge(m, ti, (a + 2) % 3)) {
				EXPECT_GE(t.edgePairWidthMm[static_cast<std::size_t>(a)], 900) << "triangle " << ti << " apex " << a;
				++checked;
			}
		}
	}
	EXPECT_GT(checked, 0);
}

TEST(NavMesh, DoorClearWidthThreadedOntoPortalEdge) {
	// A door span in a wall: DoorPortal::clearWidthMm must land on the portal edge's
	// edgeClearWidthMm for both triangles sharing it (the A* gates a door by it).
	NavMeshInput in;
	in.polygons.push_back(border({{-2000, -2000}, {4000, -2000}, {4000, 4000}, {-2000, 4000}}));
	in.polygons.push_back(blocked({{0, 0}, {800, 0}, {800, 200}, {0, 200}}, 50));
	in.polygons.push_back(NavInputPolygon{{{800, 0}, {1200, 0}, {1200, 200}, {800, 200}}, true, 50, 9}); // door span
	in.polygons.push_back(blocked({{1200, 0}, {2000, 0}, {2000, 200}, {1200, 200}}, 50));
	DoorPortal d;
	d.openingId	   = 9;
	d.a		   = {800, 0};
	d.b		   = {1200, 0};
	d.clearWidthMm = 400;
	in.doors.push_back(d);

	NavMesh m = buildNavMesh(in);
	int tagged = 0;
	for (const NavTriangle& t : m.triangles) {
		for (int e = 0; e < 3; ++e) {
			Vec2i64 a = m.vertices[t.v[e]];
			Vec2i64 b = m.vertices[t.v[(e + 1) % 3]];
			if ((a == Vec2i64{800, 0} && b == Vec2i64{1200, 0}) || (a == Vec2i64{1200, 0} && b == Vec2i64{800, 0})) {
				EXPECT_EQ(t.edgeOpening[e], 9);
				EXPECT_EQ(t.edgeClearWidthMm[e], 400) << "door clear width must thread onto the portal edge";
				++tagged;
			}
		}
	}
	EXPECT_EQ(tagged, 2) << "both triangles sharing the door edge carry the clear width";
}

// Random scenes: rotated obstacle and water rectangles overlapping each other and the
// border (crossings the arrangement snap-rounds), solid and hole-capable water, and
// lattice squares that meet at corners and share edges.
TEST(NavMesh, RandomObstacleScenesMatchOracle) {
	std::mt19937								 rng(0x493);
	std::uniform_int_distribution<int>			 die(0, 9);
	std::uniform_int_distribution<std::int64_t> pos(-1000, 21000);
	std::uniform_int_distribution<std::int64_t> half(50, 1500);
	std::uniform_int_distribution<std::int64_t> cell(0, 9);
	std::uniform_real_distribution<double>		 turn(0.0, 6.2831853);
	for (int scene = 0; scene < 12; ++scene) {
		NavMeshInput  in;
		in.polygons.push_back(border(square(0, 0, 20000)));
		const int rects = 20 + die(rng) * 6;
		for (int r = 0; r < rects; ++r) {
			const Vec2i64 c{pos(rng), pos(rng)};
			const double  a	 = die(rng) < 5 ? 0.0 : turn(rng);
			const double  hx = static_cast<double>(half(rng));
			const double  hy = static_cast<double>(half(rng));
			std::vector<Vec2i64> ring;
			for (int k = 0; k < 4; ++k) {
				const double lx = (k == 0 || k == 3) ? -hx : hx;
				const double ly = k < 2 ? -hy : hy;
				ring.push_back({c.x + std::llround(lx * std::cos(a) - ly * std::sin(a)), c.y + std::llround(lx * std::sin(a) + ly * std::cos(a))});
			}
			const int kind = die(rng);
			in.polygons.push_back(NavInputPolygon{ring, true, kind < 2 ? -1 : -2, kNoOpening, kind == 0});
		}
		const int squares = die(rng);
		for (int s = 0; s < squares; ++s) {
			const Vec2i64 corner{cell(rng) * 2000, cell(rng) * 2000};
			in.polygons.push_back(NavInputPolygon{square(corner.x, corner.y, 2000), true, -1, kNoOpening, die(rng) < 3});
		}
		SCOPED_TRACE("scene " + std::to_string(scene));
		expectWholeBorderTriangulated(in, buildNavMesh(in), 500);
	}
}
