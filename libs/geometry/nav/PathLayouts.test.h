#pragma once

#include "../core/Vec2i64.h"
#include "../predicates/Predicates.h"
#include "FlatNavMesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <random>
#include <unordered_set>
#include <utility>
#include <vector>

// The layouts the path tests walk, on flat ground and laid on the planet.

namespace geometry::nav::testing {

	inline NavInputPolygon border(std::vector<Vec2i64> ring) {
		return {std::move(ring), false, 1};
	}

	inline NavInputPolygon blocked(std::vector<Vec2i64> ring, std::int64_t id) {
		return {std::move(ring), true, id};
	}

	// A blocked ring that is a pathable door's footprint: provenance = segment id,
	// openingId = the door. Truth-walkable; belief-gated by knowing both.
	inline NavInputPolygon doorSpan(std::vector<Vec2i64> ring, std::int64_t segId, std::int64_t openingId) {
		return {std::move(ring), true, segId, openingId};
	}

	// Wall segment ids for the four walls of a 2000x2000 box room (walls at the
	// border edges, 200 mm thick, inward). Each wall is its own belief-gated segment.
	inline constexpr std::int64_t kSegN = 100; // north
	inline constexpr std::int64_t kSegS = 101; // south
	inline constexpr std::int64_t kSegW = 102; // west
	inline constexpr std::int64_t kSegE = 103; // east
	inline constexpr std::int64_t kDoorOp = 7; // a door in the north wall

	inline const Vec2i64 kOutside{1000, -500}; // above the north wall, outside the box
	inline const Vec2i64 kInside{1000, 1000};	// box centre

	// A 2000x2000 box room, walls 200 mm thick inset from the border (the interior is
	// [200,1800]^2). The border is padded so `kOutside` is on-mesh outside the box.
	// Each wall ring is tagged with its own segment id; nothing is physically cut, so
	// the box is SEALED under truth. With `withDoor`, the north wall's middle span
	// [800,1200] is a pathable door span instead of solid.
	inline NavMeshInput buildBoxRoom(bool withDoor) {
		NavMeshInput in;
		in.polygons.push_back(border({{-2000, -2000}, {4000, -2000}, {4000, 4000}, {-2000, 4000}}));
		// South wall (bottom), west, east: solid full spans.
		in.polygons.push_back(blocked({{0, 1800}, {2000, 1800}, {2000, 2000}, {0, 2000}}, kSegS));
		in.polygons.push_back(blocked({{0, 0}, {200, 0}, {200, 2000}, {0, 2000}}, kSegW));
		in.polygons.push_back(blocked({{1800, 0}, {2000, 0}, {2000, 2000}, {1800, 2000}}, kSegE));
		// North wall (top), y in [0,200]: solid, or split into flanks + door span.
		if (withDoor) {
			in.polygons.push_back(blocked({{0, 0}, {800, 0}, {800, 200}, {0, 200}}, kSegN));					// left flank
			in.polygons.push_back(doorSpan({{800, 0}, {1200, 0}, {1200, 200}, {800, 200}}, kSegN, kDoorOp));	// door span
			in.polygons.push_back(blocked({{1200, 0}, {2000, 0}, {2000, 200}, {1200, 200}}, kSegN));			// right flank
		} else {
			in.polygons.push_back(blocked({{0, 0}, {2000, 0}, {2000, 200}, {0, 200}}, kSegN)); // solid north
		}
		return in;
	}

	// A T: a through wall along y in [1900, 2100] from x = 0 to 4000, in two pieces either side of
	// the junction square [1900, 2100]^2, and a stub south from it with the lowest id and a door.
	// The junction is its own tag, standing for all three walls.
	inline constexpr std::int64_t kStub		= 10;
	inline constexpr std::int64_t kThroughWest = 20;
	inline constexpr std::int64_t kThroughEast = 21;
	inline constexpr std::int64_t kTJunction	= kBlockerGroupTagBase + 1;
	inline constexpr std::int64_t kStubDoor	= 8;

	inline const std::vector<Vec2i64> kTJunctionRing = {{1900, 1900}, {2100, 1900}, {2100, 2100}, {1900, 2100}};
	// The straight line between them crosses the through wall at the junction's centre.
	inline const Vec2i64 kNorthOfT{1500, 1000};
	inline const Vec2i64 kSouthOfT{2500, 3000};

	inline std::vector<NavInputPolygon> tWalls(bool junctionIsGroup) {
		std::vector<NavInputPolygon> walls;
		walls.push_back(blocked({{0, 1900}, {1900, 1900}, {1900, 2100}, {0, 2100}}, kThroughWest));
		walls.push_back(blocked({{2100, 1900}, {4000, 1900}, {4000, 2100}, {2100, 2100}}, kThroughEast));
		walls.push_back(blocked({{1900, 2100}, {2100, 2100}, {2100, 2900}, {1900, 2900}}, kStub));
		walls.push_back(doorSpan({{1900, 2900}, {2100, 2900}, {2100, 3300}, {1900, 3300}}, kStub, kStubDoor));
		walls.push_back(blocked({{1900, 3300}, {2100, 3300}, {2100, 4000}, {1900, 4000}}, kStub));
		if (junctionIsGroup) {
			NavInputPolygon junction = blocked(kTJunctionRing, kTJunction);
			junction.blockerGroup	 = {kStub, kThroughWest, kThroughEast};
			walls.push_back(std::move(junction));
		} else {
			walls.push_back(blocked(kTJunctionRing, kStub));
		}
		return walls;
	}

	inline NavMeshInput tJunction(bool junctionIsGroup) {
		NavMeshInput in;
		in.polygons.push_back(border({{-2000, -2000}, {6000, -2000}, {6000, 6000}, {-2000, 6000}}));
		for (NavInputPolygon& wall : tWalls(junctionIsGroup)) {
			in.polygons.push_back(std::move(wall));
		}
		return in;
	}

	inline NavInputPolygon water(std::vector<Vec2i64> ring, std::int64_t id) {
		return {std::move(ring), true, id};
	}

	// A full-width water band split by a single 400 mm gap (x in [1800,2200]); the
	// only way from below to above is through that gap.
	inline NavMeshInput buildGappedBand() {
		NavMeshInput in;
		in.polygons.push_back(border({{0, 0}, {4000, 0}, {4000, 2000}, {0, 2000}}));
		in.polygons.push_back(water({{0, 900}, {1800, 900}, {1800, 1100}, {0, 1100}}, -10));
		in.polygons.push_back(water({{2200, 900}, {4000, 900}, {4000, 1100}, {2200, 1100}}, -11));
		return in;
	}

	inline constexpr std::int64_t kWestWall = 10;
	inline constexpr std::int64_t kEastWall = 11;

	// Two walls across a 4 x 2 m box, their ends `gap` mm apart from x = 1800: the only way
	// from below to above. The east one is a wall, or water with `eastTag` < 0.
	inline NavMeshInput buildWallGap(std::int64_t gap, std::int64_t eastTag = kEastWall) {
		NavMeshInput in;
		in.polygons.push_back(border({{0, 0}, {4000, 0}, {4000, 2000}, {0, 2000}}));
		in.polygons.push_back(blocked({{0, 900}, {1800, 900}, {1800, 1100}, {0, 1100}}, kWestWall));
		in.polygons.push_back(blocked({{1800 + gap, 900}, {4000, 900}, {4000, 1100}, {1800 + gap, 1100}}, eastTag));
		return in;
	}

	inline Vec2i64 belowWallGap(std::int64_t gap) {
		return {1800 + gap / 2, 300};
	}
	inline Vec2i64 aboveWallGap(std::int64_t gap) {
		return {1800 + gap / 2, 1700};
	}

	inline std::unordered_set<std::uint64_t> knowing(std::initializer_list<std::int64_t> segments) {
		std::unordered_set<std::uint64_t> out;
		for (const std::int64_t s : segments) {
			out.insert(static_cast<std::uint64_t>(s));
		}
		return out;
	}

	// A wall whose side on the slot is cut every 20 mm, x from outerX to slotX, y 900 to 1900.
	inline NavInputPolygon slotWall(std::int64_t outerX, std::int64_t slotX, std::int64_t tag) {
		std::vector<Vec2i64> ring{{outerX, 900}, {slotX, 900}};
		for (std::int64_t y = 920; y <= 1900; y += 20) {
			ring.push_back({slotX, y});
		}
		ring.push_back({outerX, 1900});
		if (outerX > slotX) {
			std::reverse(ring.begin(), ring.end());
		}
		return blocked(ring, tag);
	}

	// Two tall walls 400 mm apart in a 4 x 2 m box: a slot open below, at y 900, and shut
	// above but for the 100 mm strip between the walls' tops and the box; the slot is a ladder of
	// thin triangles.
	inline NavMeshInput slotLayout() {
		NavMeshInput in;
		in.polygons.push_back(border({{0, 0}, {4000, 0}, {4000, 2000}, {0, 2000}}));
		in.polygons.push_back(slotWall(-10, 1800, kWestWall));
		in.polygons.push_back(slotWall(4010, 2200, kEastWall));
		return in;
	}

	struct Rect {
		std::int64_t x0, y0, x1, y1;
	};

	// Walls of axis-aligned rects in a 6 x 4 m box: a long slab with both ends open, a
	// C round a pocket (whose way in is behind the start of anything inside it), and
	// posts, so shortest walks wrap ends, double back, and thread gaps.
	inline const std::vector<Rect>& refereeRects() {
		static const std::vector<Rect> rects = {
			{800, 1400, 4400, 1600},  // slab
			{3600, 2200, 5200, 2400}, // C: top
			{5000, 2200, 5200, 3600}, // C: back (overlapping its arms, so no seam is open)
			{3600, 3400, 5200, 3600}, // C: bottom
			{1200, 2400, 1600, 2800}, // posts
			{2200, 2800, 2600, 3200},
			{1800, 400, 2200, 800},
		};
		return rects;
	}

	// The rects as placed obstacles (common knowledge), or with `walls` as walls, each its own id.
	inline NavMeshInput refereeInput(const std::vector<Rect>& rects, bool walls = false) {
		NavMeshInput in;
		in.polygons.push_back({{{0, 0}, {6000, 0}, {6000, 4000}, {0, 4000}}, false, 1});
		std::int64_t id = walls ? 40 : -40;
		for (const Rect& r : rects) {
			in.polygons.push_back({{{r.x0, r.y0}, {r.x1, r.y0}, {r.x1, r.y1}, {r.x0, r.y1}}, true, id});
			id += walls ? 1 : -1;
		}
		return in;
	}

	inline std::int64_t between(std::mt19937& rng, std::int64_t lo, std::int64_t hi) {
		return lo + static_cast<std::int64_t>(rng() % static_cast<std::uint32_t>(hi - lo + 1));
	}

	// A wall 200 mm thick across the box, its ends somewhere inside, and 3 to 8 square
	// posts, from `rng`.
	inline std::vector<Rect> wallAndPosts(std::mt19937& rng) {
		auto			  within = [&](std::int64_t lo, std::int64_t hi) { return between(rng, lo, hi); };
		std::vector<Rect> rects;
		const std::int64_t wy = within(1500, 2500);
		rects.push_back({within(300, 2500), wy, within(3500, 5700), wy + 200});
		const int posts = 3 + static_cast<int>(rng() % 6);
		for (int k = 0; k < posts; ++k) {
			const std::int64_t x = within(100, 5500);
			const std::int64_t y = within(100, 3500);
			const std::int64_t s = within(100, 500);
			rects.push_back({x, y, x + s, y + s});
		}
		return rects;
	}

	// 6 to 12 rects in the box, walls 200 mm thick and 0.8 to 3 m long or posts 0.1 to 0.5 m
	// square, none touching another, from `rng`.
	inline std::vector<Rect> wallsAndPosts(std::mt19937& rng) {
		std::vector<Rect> rects;
		const int		  count = 6 + static_cast<int>(rng() % 7);
		for (int k = 0; k < count; ++k) {
			const bool		   wall	  = rng() % 2 == 0;
			const bool		   across = rng() % 2 == 0;
			const std::int64_t x	  = between(rng, 100, 5400);
			const std::int64_t y	  = between(rng, 100, 3400);
			const std::int64_t length = wall ? between(rng, 800, 3000) : between(rng, 100, 500);
			const std::int64_t thick  = wall ? 200 : length;
			const Rect		   r	  = across ? Rect{x, y, std::min<std::int64_t>(x + length, 5900), y + thick} : Rect{x, y, x + thick, std::min<std::int64_t>(y + length, 3900)};
			if (std::none_of(rects.begin(), rects.end(), [&](const Rect& q) { return !(r.x1 < q.x0 || q.x1 < r.x0 || r.y1 < q.y0 || q.y1 < r.y0); })) {
				rects.push_back(r);
			}
		}
		return rects;
	}

	// A strip 40 mm wide with staggered corners along both sides.
	inline NavMeshInput sliverStrip() {
		std::vector<Vec2i64> ring;
		for (std::int64_t x = 0; x <= 6000; x += 500) {
			ring.push_back({x, 0});
		}
		ring.push_back({6000, 40});
		for (std::int64_t x = 5750; x > 0; x -= 500) {
			ring.push_back({x, 40});
		}
		ring.push_back({0, 40});
		NavMeshInput in;
		in.polygons.push_back(border(std::move(ring)));
		return in;
	}

	// A closed room whose bottom wall has a door 200 mm clear.
	inline NavMeshInput clearWidthRoom() {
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
		door.clearWidthMm = 200; // doorway is 200 mm clear
		in.doors.push_back(door);
		return in;
	}

	// The box room with a 0.9 m door between its north wall's flanks.
	inline NavMeshInput doorBetweenWalls() {
		NavMeshInput in;
		in.polygons.push_back(border({{-2000, -2000}, {4000, -2000}, {4000, 4000}, {-2000, 4000}}));
		in.polygons.push_back(blocked({{0, 1800}, {2000, 1800}, {2000, 2000}, {0, 2000}}, kSegS));
		in.polygons.push_back(blocked({{0, 0}, {200, 0}, {200, 2000}, {0, 2000}}, kSegW));
		in.polygons.push_back(blocked({{1800, 0}, {2000, 0}, {2000, 2000}, {1800, 2000}}, kSegE));
		in.polygons.push_back(blocked({{0, 0}, {550, 0}, {550, 200}, {0, 200}}, kSegN));
		in.polygons.push_back(doorSpan({{550, 0}, {1450, 0}, {1450, 200}, {550, 200}}, kSegN, kDoorOp));
		in.polygons.push_back(blocked({{1450, 0}, {2000, 0}, {2000, 200}, {1450, 200}}, kSegN));
		in.doors.push_back({kDoorOp, {550, 100}, {1450, 100}, 900});
		return in;
	}

	// Two wedges of water with their tips 600 mm apart, the only way through between them.
	inline NavMeshInput facingTips() {
		NavMeshInput in;
		in.polygons.push_back(border({{0, 0}, {4000, 0}, {4000, 2000}, {0, 2000}}));
		// Left wedge spanning top-to-bottom with its tip poking right to (1700,1000).
		in.polygons.push_back(water({{0, -10}, {1700, 1000}, {0, 2010}, {-10, 2010}, {-10, -10}}, -10));
		// Right wedge with its tip poking left to (2300,1000).
		in.polygons.push_back(water({{4000, -10}, {4010, -10}, {4010, 2010}, {4000, 2010}, {2300, 1000}}, -11));
		return in;
	}

	// A 450 mm slot between walls 1 and 2, filled and closed by walls 3 to 5.
	inline NavMeshInput filledSlot() {
		NavMeshInput in;
		in.polygons.push_back(border({{-3000, -3000}, {3000, -3000}, {3000, 3000}, {-3000, 3000}}));
		in.polygons.push_back(blocked({{-1000, 225}, {1000, 225}, {1000, 1025}, {-1000, 1025}}, 1));
		in.polygons.push_back(blocked({{-1000, -1025}, {1000, -1025}, {1000, -225}, {-1000, -225}}, 2));
		in.polygons.push_back(blocked({{-1000, -225}, {1000, -225}, {1000, 225}, {-1000, 225}}, 3));
		in.polygons.push_back(blocked({{-1800, -1025}, {-1000, -1025}, {-1000, 1025}, {-1800, 1025}}, 4));
		in.polygons.push_back(blocked({{1000, -1025}, {1800, -1025}, {1800, 1025}, {1000, 1025}}, 5));
		return in;
	}

	// Obstacles scattered over a 20 m square, no two nearer than 50 mm: boxes, or octagons the size of a tree's foot.
	struct Scatter {
		std::vector<std::vector<Vec2i64>> rings;

		static constexpr std::int64_t kWide = 20'000;

		static std::vector<Vec2i64> square() { return {{0, 0}, {kWide, 0}, {kWide, kWide}, {0, kWide}}; }

		NavMeshInput input() const {
			NavMeshInput in;
			in.polygons.push_back(border(square()));
			for (const std::vector<Vec2i64>& ring : rings) {
				in.polygons.push_back(blocked(ring, static_cast<std::int64_t>(in.polygons.size()) + 1));
			}
			return in;
		}

		double distanceTo(const Vec2i64& spot, std::size_t ring) const {
			double nearest = std::numeric_limits<double>::infinity();
			for (std::size_t i = 0; i < rings[ring].size(); ++i) {
				nearest = std::min(nearest, distanceToSegment(spot, rings[ring][i], rings[ring][(i + 1) % rings[ring].size()]));
			}
			return nearest;
		}

		// How far a corner is from the nearest of the other obstacles and the square's edge.
		double gapAt(std::size_t ring, const Vec2i64& corner) const {
			double gap = static_cast<double>(std::min({corner.x, corner.y, kWide - corner.x, kWide - corner.y}));
			for (std::size_t other = 0; other < rings.size(); ++other) {
				gap = other == ring ? gap : std::min(gap, distanceTo(corner, other));
			}
			return gap;
		}

		// How much nearer than `radius` the legs of a walk come to a corner, at the most. Not counting the corners of gaps
		// narrower than two radii.
		double mostShort(const std::vector<Vec2i64>& walk, double radius) const {
			double most = 0.0;
			for (std::size_t ring = 0; ring < rings.size(); ++ring) {
				for (const Vec2i64& corner : rings[ring]) {
					double nearest = radius;
					for (std::size_t leg = 0; leg + 1 < walk.size(); ++leg) {
						nearest = std::min(nearest, distanceToSegment(corner, walk[leg], walk[leg + 1]));
					}
					if (radius - nearest > most && gapAt(ring, corner) >= 2.0 * radius) {
						most = radius - nearest;
					}
				}
			}
			return most;
		}

		bool isCrossedBy(const std::vector<Vec2i64>& walk) const {
			for (std::size_t leg = 0; leg + 1 < walk.size(); ++leg) {
				for (const std::vector<Vec2i64>& ring : rings) {
					for (std::size_t i = 0; i < ring.size(); ++i) {
						const SegmentRelation meets = intersectSegments(walk[leg], walk[leg + 1], ring[i], ring[(i + 1) % ring.size()]).relation;
						if (meets != SegmentRelation::Disjoint) {
							return true;
						}
					}
				}
			}
			return std::ranges::any_of(walk, [](const Vec2i64& spot) { return spot.x <= 0 || spot.y <= 0 || spot.x >= kWide || spot.y >= kWide; });
		}

		// At least a colonist's radius from everything.
		Vec2i64 clearSpot(std::mt19937& random) const {
			for (;;) {
				const Vec2i64 spot{between(random, 400, kWide - 400), between(random, 400, kWide - 400)};
				bool		  isClear = true;
				for (std::size_t ring = 0; ring < rings.size() && isClear; ++ring) {
					isClear = distanceTo(spot, ring) >= 300.0 && !contains(rings[ring], spot);
				}
				if (isClear) {
					return spot;
				}
			}
		}

		static bool contains(const std::vector<Vec2i64>& ring, const Vec2i64& spot) {
			for (std::size_t i = 0; i < ring.size(); ++i) {
				if (orientation(ring[i], ring[(i + 1) % ring.size()], spot) == Orientation::Clockwise) {
					return false;
				}
			}
			return true;
		}
	};

	inline Scatter scatter(std::mt19937& random, std::size_t most, bool areBoxes) {
		Scatter									  out;
		std::vector<std::pair<Vec2i64, std::int64_t>> discs;
		for (int attempt = 0; attempt < 400 && out.rings.size() < most; ++attempt) {
			const Vec2i64	   at{between(random, 1500, 18500), between(random, 1500, 18500)};
			const std::int64_t size = areBoxes ? between(random, 300, 1500) : between(random, 120, 350);
			const bool		   isFree = std::ranges::none_of(discs, [&](const auto& other) {
				const std::int64_t apart = size + other.second + 50;
				return dot(at - other.first, at - other.first) <= Int128::product(apart, apart);
			});
			if (!isFree) {
				continue;
			}
			discs.emplace_back(at, size);
			const int			 sides = areBoxes ? 4 : 8;
			const double		 turn = static_cast<double>(between(random, 0, 6283)) / 1000.0;
			std::vector<Vec2i64> ring;
			for (int side = 0; side < sides; ++side) {
				const double angle = turn + 2.0 * std::numbers::pi * side / sides;
				ring.push_back(at + Vec2i64{std::llround(static_cast<double>(size) * std::cos(angle)), std::llround(static_cast<double>(size) * std::sin(angle))});
			}
			out.rings.push_back(std::move(ring));
		}
		return out;
	}

} // namespace geometry::nav::testing
