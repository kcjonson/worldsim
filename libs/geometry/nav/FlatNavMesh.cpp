#include "FlatNavMesh.h"

#include "../arrangement/Arrangement.h"
#include "../core/Int128.h"
#include "../predicates/Predicates.h"
#include "../triangulation/ConstrainedDelaunay.h"
#include "CorridorWidth.h"
#include "PathSearch.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

// nav/CorridorWidth.h's measures in whole millimetres, exact. They are where a point's own type is, for its templates to find.
namespace geometry {

	// Is the angle of triangle (point, vertex, other) at `vertex` strictly obtuse? True iff the foot
	// of the perpendicular from `point` to the line through the other two falls strictly beyond
	// `vertex` (so `vertex` is the segment's closest point to `point`). Exact: the sign of a dot.
	inline bool obtuseAt(const Vec2i64& point, const Vec2i64& vertex, const Vec2i64& other) {
		return dot(point - vertex, other - vertex).sign() < 0;
	}

	// floor(sqrt(S)) for an exact non-negative squared length S (mm^2). Binary search on k with
	// k*k <= S, all in Int128; no floating point. The inputs are squared distances between mesh
	// vertices, coordinate DELTAS bounded by the meshed span, so k stays under
	// floor(sqrt(INT64_MAX)) for a mesh spanning less than about 2,000 km; coordinates themselves
	// are world-absolute.
	inline std::int64_t floorSqrtSquared(const Int128& s) {
		if (s.sign() <= 0) {
			return 0;
		}
		std::int64_t lo = 0;
		std::int64_t hi = 3037000499;
		while (lo < hi) {
			const std::int64_t mid = lo + (hi - lo + 1) / 2;
			if (Int128::product(mid, mid) <= s) {
				lo = mid;
			} else {
				hi = mid - 1;
			}
		}
		return lo;
	}

	// floor(sqrt(crossVal^2 / den)) for the perpendicular distance from a point to a line: the
	// squared distance is the rational crossVal^2 / den (den = |edge|^2 > 0). Largest k with
	// k*k*den <= crossVal^2, decided exactly by compareSquareToProduct. No division, no floating
	// point.
	inline std::int64_t floorSqrtRational(const Int128& crossVal, const Int128& den) {
		if (crossVal.sign() == 0 || den.sign() <= 0) {
			return 0;
		}
		std::int64_t lo = 0;
		std::int64_t hi = 3037000499;
		while (lo < hi) {
			const std::int64_t mid = lo + (hi - lo + 1) / 2;
			const Int128	   kSq = Int128::product(mid, mid);
			if (Int128::compareSquareToProduct(crossVal, kSq, den) >= 0) {
				lo = mid;
			} else {
				hi = mid - 1;
			}
		}
		return lo;
	}

	// Distance (floored to mm) from `point` to the segment [from, to]: the perpendicular distance when
	// the foot lies on the segment, else the nearer endpoint's.
	inline std::int64_t floorDistancePointToSegment(const Vec2i64& point, const Vec2i64& from, const Vec2i64& to) {
		const Vec2i64 edge = to - from;
		const Vec2i64 fromToPoint = point - from;
		if (edge.x == 0 && edge.y == 0) {
			return floorSqrtSquared(dot(fromToPoint, fromToPoint));
		}
		const Int128 along = dot(fromToPoint, edge);
		if (along.sign() <= 0) {
			return floorSqrtSquared(dot(fromToPoint, fromToPoint));
		}
		const Int128 edgeSquared = dot(edge, edge);
		if (along >= edgeSquared) {
			const Vec2i64 toToPoint = point - to;
			return floorSqrtSquared(dot(toToPoint, toToPoint));
		}
		return floorSqrtRational(cross(edge, fromToPoint), edgeSquared);
	}

	// floor(|offset|) < bound, decided on squares: no root is taken.
	inline bool lengthBelow(const Vec2i64& offset, std::int64_t bound) {
		return dot(offset, offset) < Int128::product(bound, bound);
	}

	// floor(distance from `point` to the line through `from` and `to`) < bound, on squares:
	// cross^2 < bound^2 * |edge|^2.
	inline bool lineDistanceBelow(const Vec2i64& point, const Vec2i64& from, const Vec2i64& to, std::int64_t bound) {
		const Vec2i64 edge = to - from;
		return Int128::compareSquareToProduct(cross(edge, point - from), Int128::product(bound, bound), dot(edge, edge)) < 0;
	}

	// floor(distance from `point` to the segment [from, to]) < bound, on squares: the nearer end's
	// distance when the foot of the perpendicular lies off the segment, else the line's.
	inline bool segmentDistanceBelow(const Vec2i64& point, const Vec2i64& from, const Vec2i64& to, std::int64_t bound) {
		if (dot(point - from, to - from).sign() <= 0) {
			return lengthBelow(point - from, bound);
		}
		if (dot(point - to, from - to).sign() <= 0) {
			return lengthBelow(point - to, bound);
		}
		return lineDistanceBelow(point, from, to, bound);
	}

	inline std::int64_t floorLength(const Vec2i64& offset) {
		return floorSqrtSquared(dot(offset, offset));
	}

} // namespace geometry

namespace geometry::nav {

	inline NavView readFrom(const NavView& view, std::uint32_t /*apex*/) {
		return view;
	}

	// Demyen Algorithm 2: SearchWidth. Walk across non-obstacle edges from apex C, bounded above
	// by the closest obstacle found so far (`bound`, a floored mm distance), returning the
	// tightened bound. `ti`/`e` is the edge being entered. The visit marks only guard against a
	// non-Delaunay sliver: Demyen proves (Thm 4.3.4/4.3.6) a CDT width search never revisits a
	// triangle, and an already-visited triangle was fully explored from this apex, so no obstacle
	// is dropped.
	template <typename View, typename Blocked, typename FirstVisit, typename Point>
	corridor::Width searchWidth(
		const View&	 view,
		Blocked&	 blocked,
		FirstVisit&	 firstVisit,
		const Point& apexPoint,
		std::int32_t   ti,
		int			   e,
		corridor::Width bound
	) {
		const NavTriangle& tri = view.triangle(ti);
		const auto		   from = view.vertex(tri.v[static_cast<std::size_t>(e)]);
		const auto		   to = view.vertex(tri.v[static_cast<std::size_t>((e + 1) % 3)]);

		// Prune: if the foot of the perpendicular from the apex to the edge's line is off the edge,
		// nothing across this edge is in the wedge (Demyen Fig. 4.13-4.14) but the nearer end,
		// which bounds the width when it ends an obstacle edge.
		const bool atFrom = obtuseAt(apexPoint, from, to);
		if (atFrom || obtuseAt(apexPoint, to, from)) {
			const std::uint32_t nearEnd = tri.v[static_cast<std::size_t>(atFrom ? e : (e + 1) % 3)];
			const auto			nearPoint = view.vertex(nearEnd);
			if (lengthBelow(nearPoint - apexPoint, bound.mm)) {
				if (const std::int32_t face = corridor::obstacleFaceAtVertex(view, blocked, ti, nearEnd); face != corridor::kNoFace) {
					return {floorLength(nearPoint - apexPoint), face};
				}
			}
			return bound;
		}
		// The foot is on the segment here, so its distance is the line distance.
		if (!lineDistanceBelow(apexPoint, from, to, bound.mm)) {
			return bound;
		}
		if (const std::int32_t face = corridor::obstacleFaceOfEdge(view, blocked, ti, e); face != corridor::kNoFace) {
			return {floorDistancePointToSegment(apexPoint, from, to), face};
		}
		const std::int32_t neighbor = tri.neighbor[static_cast<std::size_t>(e)];
		if (neighbor < 0) {
			return bound; // a blocked face's mesh-boundary edge: impassable on both sides
		}
		if (!firstVisit(neighbor)) {
			return bound;
		}
		const NavTriangle& opposite = view.triangle(neighbor);
		int				   back = -1;
		for (int k = 0; k < 3; ++k) {
			if (opposite.neighbor[static_cast<std::size_t>(k)] == ti) {
				back = k;
				break;
			}
		}
		if (back < 0) {
			return bound; // adjacency inconsistency; bail safely
		}
		corridor::Width out = bound;
		out = searchWidth(view, blocked, firstVisit, apexPoint, neighbor, (back + 1) % 3, out);
		out = searchWidth(view, blocked, firstVisit, apexPoint, neighbor, (back + 2) % 3, out);
		return out;
	}

	// The rest of widthAt: what lies across the edge opposite the apex, `width` being what the
	// triangle's own corners allow.
	template <typename Blocked, typename FirstVisit>
	corridor::Width acrossBase(const NavView& view, Blocked& blocked, FirstVisit& firstVisit, std::int32_t ti, int apex, corridor::Width width) {
		const NavTriangle& tri			= view.triangle(ti);
		const int		   oppositeEdge = (apex + 1) % 3;
		const Vec2i64	   apexPoint	= view.vertex(tri.v[static_cast<std::size_t>(apex)]);
		const Vec2i64	   baseStart	= view.vertex(tri.v[static_cast<std::size_t>(oppositeEdge)]);
		const Vec2i64	   baseEnd		= view.vertex(tri.v[static_cast<std::size_t>((apex + 2) % 3)]);
		// An obtuse base angle: the nearer base vertex is the closest obstacle in the wedge, and
		// crossing the opposite edge would leave it.
		if (obtuseAt(apexPoint, baseStart, baseEnd) || obtuseAt(apexPoint, baseEnd, baseStart)) {
			return width;
		}
		if (lineDistanceBelow(apexPoint, baseStart, baseEnd, width.mm)) {
			if (const std::int32_t face = corridor::obstacleFaceOfEdge(view, blocked, ti, oppositeEdge); face != corridor::kNoFace) {
				return {floorDistancePointToSegment(apexPoint, baseStart, baseEnd), face};
			}
		}
		firstVisit(ti);
		return searchWidth(view, blocked, firstVisit, apexPoint, ti, oppositeEdge, width);
	}

} // namespace geometry::nav

namespace geometry::nav::search {

	struct Vec2d {
		double x = 0.0;
		double y = 0.0;
	};

	inline Vec2d toD(const Vec2i64& p) {
		return {static_cast<double>(p.x), static_cast<double>(p.y)};
	}

	inline Vec2d operator+(const Vec2d& a, const Vec2d& b) {
		return {a.x + b.x, a.y + b.y};
	}
	inline Vec2d operator-(const Vec2d& a, const Vec2d& b) {
		return {a.x - b.x, a.y - b.y};
	}
	inline Vec2d operator*(const Vec2d& a, double s) {
		return {a.x * s, a.y * s};
	}

	inline double lengthD(const Vec2d& a) {
		return std::sqrt(a.x * a.x + a.y * a.y);
	}

	inline double distanceD(const Vec2d& a, const Vec2d& b) {
		return lengthD(b - a);
	}

	// Signed doubled area of triangle (a, b, c); >0 when CCW. Matches the
	// orientation predicate's sign convention but in double for the funnel's
	// shape math only.
	inline double area2(const Vec2d& a, const Vec2d& b, const Vec2d& c) {
		return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
	}

	// The point of segment [a, b] where the walk p -> point -> target is shortest: the
	// straight line's crossing when it crosses, else the nearer end. The walk's length
	// is convex along the segment, so this is its minimum; reflecting the target across
	// the segment's line covers a target on p's side.
	inline Vec2d shortestCrossing(const Vec2d& a, const Vec2d& b, const Vec2d& p, const Vec2d& target) {
		const Vec2d	 d	  = b - a;
		const double len2 = d.x * d.x + d.y * d.y;
		if (len2 <= 0.0) {
			return a;
		}
		const double sideP = area2(a, b, p);
		if (sideP == 0.0) {
			// p on the line: the nearest point of the segment to p is best.
			return a + d * std::clamp(((p.x - a.x) * d.x + (p.y - a.y) * d.y) / len2, 0.0, 1.0);
		}
		Vec2d aim = target;
		if ((sideP > 0.0) == (area2(a, b, target) > 0.0)) {
			const double k = 2.0 * ((target.x - a.x) * d.x + (target.y - a.y) * d.y) / len2;
			aim			   = a + d * k - (target - a);
		}
		const Vec2d	 w	   = aim - p;
		const double denom = d.x * w.y - d.y * w.x;
		double		 u	   = 0.5;
		if (denom != 0.0) {
			u = ((p.x - a.x) * w.y - (p.y - a.y) * w.x) / denom;
		}
		return a + d * std::clamp(u, 0.0, 1.0);
	}

	template <> struct PathSurface<NavView> {
		using Point = Vec2i64;
		using Spot	= Vec2d;

		static constexpr bool		  kDoorCornersAreFree = false;
		static constexpr std::int64_t kFreeCornerSlackMm  = 0;

		PathSurface(const NavView& /*mesh*/, const Vec2i64& /*start*/) {}

		static std::int32_t locate(const NavView& mesh, const Vec2i64& p) { return mesh.locate(p); }

		static Vec2d   spot(const Vec2i64& p) { return toD(p); }
		static Vec2i64 rounded(const Vec2d& p) {
			return {static_cast<std::int64_t>(std::llround(p.x)), static_cast<std::int64_t>(std::llround(p.y))};
		}
		static bool	  same(const Vec2d& a, const Vec2d& b) { return a.x == b.x && a.y == b.y; }
		static double distance(const Vec2d& a, const Vec2d& b) { return distanceD(a, b); }
		static double turn(const Vec2d& a, const Vec2d& b, const Vec2d& c) { return area2(a, b, c); }
		static double lean(const Vec2d& a, const Vec2d& b, const Vec2d& c) { return area2(a, b, c); }
		// `offset` from `from` toward `to`, and no further than `to`, or than the middle with `half`.
		static Vec2d pulledIn(const Vec2d& from, const Vec2d& to, double offset, bool half) {
			const double length = distance(from, to);
			if (length <= 0.0) {
				return from;
			}
			return from + ((to - from) * (1.0 / length)) * std::min(offset, half ? length * 0.5 : length);
		}
		static Vec2d shortestCrossing(const Vec2d& a, const Vec2d& b, const Vec2d& from, const Vec2d& target) {
			return search::shortestCrossing(a, b, from, target);
		}
		static constexpr bool pastSight(const Vec2d&, const Vec2d&, const Vec2d&, const Vec2d&) { return false; }

		using Heading = Vec2d;
		struct Leg {
			Vec2d	from;
			Vec2d	to;
			Heading ahead;
			Heading aheadAtEnd;
		};
		static Leg legBetween(const Vec2d& a, double aLeft, const Vec2d& b, double bLeft) {
			const Vec2d	 gap = b - a;
			const double squared = gap.x * gap.x + gap.y * gap.y;
			if (squared <= 0.0) {
				return {a, b, {}, {}};
			}
			const double length = std::sqrt(squared);
			const double drift = std::clamp(bLeft - aLeft, -length, length);
			const double straight = std::sqrt(std::max(0.0, squared - drift * drift));
			const Vec2d	 left = (Vec2d{-gap.y, gap.x} * straight + gap * drift) * (1.0 / squared);
			const Vec2d	 ahead{left.y, -left.x};
			return {a - left * aLeft, b - left * bLeft, ahead, ahead};
		}
		struct Beside {
			double along;
			double beyond;
			double left;
		};
		static Beside beside(const Leg& leg, const Vec2d& spot) {
			const Vec2d first = spot - leg.from;
			const Vec2d last = spot - leg.to;
			return {
				first.x * leg.ahead.x + first.y * leg.ahead.y,
				last.x * leg.ahead.x + last.y * leg.ahead.y,
				first.y * leg.ahead.x - first.x * leg.ahead.y
			};
		}
		struct Turn {
			double left;
			double on;
		};
		static Turn turnBetween(const Vec2d& /*center*/, const Heading& heading, const Heading& other) {
			return {heading.x * other.y - heading.y * other.x, heading.x * other.x + heading.y * other.y};
		}
		static Vec2d turned(const Vec2d& center, const Vec2d& spot, double cosine, double sine) {
			const Vec2d arm = spot - center;
			return center + Vec2d{arm.x * cosine - arm.y * sine, arm.x * sine + arm.y * cosine};
		}
		static bool			  onLine(const Vec2i64& a, const Vec2i64& b, const Vec2i64& p) { return orientation(a, b, p) == Orientation::Collinear; }
		// True of a walk that turns straight back at b as well: it loses b, though its cost counts the way there.
		static bool			  runsOn(const Vec2i64& a, const Vec2i64& b, const Vec2i64& p) { return onLine(a, b, p); }

		static std::uint64_t tieKey(const std::array<Vec2i64, 3>& corners, const std::array<Vec2i64, 2>& entry, const Vec2d& apex) {
			const Vec2i64 cornerSum = corners[0] + corners[1] + corners[2];
			const Vec2i64 entrySum	= entry[0] + entry[1];
			std::uint64_t key		= mixKey(static_cast<std::uint64_t>(cornerSum.x), static_cast<std::uint64_t>(cornerSum.y));
			key						= mixKey(mixKey(key, static_cast<std::uint64_t>(entrySum.x)), static_cast<std::uint64_t>(entrySum.y));
			return mixKey(mixKey(key, std::bit_cast<std::uint64_t>(apex.x)), std::bit_cast<std::uint64_t>(apex.y));
		}
	};

} // namespace geometry::nav::search

namespace geometry::nav {

	namespace {

	// An input ring as classification reads it: scaled by 3, with its box.
	struct SampleRing {
		std::vector<Vec2i64> ring3;
		Vec2i64				 lo3;
		Vec2i64				 hi3;
		bool				 blocked		= false;
		std::int64_t		 provenance		= kNoProvenance;
		std::int64_t		 opening		= kNoOpening;
		bool				 holeCapable	= false;
		bool				 coverOnly		= false;
		Int128				 areaDoubledAbs = Int128(0); // smallest-containing ranking (unscaled)
		bool				 counterClockwise = true;
	};

	// Ground outlines may overlap, nest, touch, or share sides; ground is wherever a point is inside any of them. An edge of
	// one is arranged only along its boundary intervals, the stretches where ground differs across it.

	// Boxes over a ring's edges, so groundBoundaries reads only the edges near the line it
	// walks: a leaf box over each run of kRingEdgeRun consecutive edges, then levels of boxes
	// each over two of the level below, up to one over the whole ring. Level 0, the leaves,
	// starts at boxes[0]; level k at boxes[levelStart[k]].
	struct RingEdgeBoxes {
		std::vector<std::array<Vec2i64, 2>> boxes; // low, high
		std::vector<std::int32_t>			levelStart;
	};

	constexpr std::int32_t kRingEdgeRun = 16;

	// A ground ring as groundBoundaries reads it.
	struct GroundRing {
		const std::vector<Vec2i64>* outline	  = nullptr;
		const RingEdgeBoxes*		edgeBoxes = nullptr; // of outline
		Vec2i64						lo;
		Vec2i64						hi;
		bool						counterClockwise = true;
		RingId						id				 = kNoRing;
	};

	// The point a + (num / den)(b - a) of an edge a -> b, den > 0.
	struct EdgeParam {
		std::int64_t num = 0;
		std::int64_t den = 1;
	};

	inline bool paramEqual(const EdgeParam& first, const EdgeParam& second) {
		return Int128::product(first.num, second.den) == Int128::product(second.num, first.den);
	}

	// A boundary interval of a ground edge: exactly the stretch [fromAt, toAt] of it, and
	// the segment the arrangement takes, from -> to. An end on the edge's own corner or on
	// another outline's vertex is that point; an end where another ground edge crosses is
	// that crossing rounded as the arrangement rounds two crossing segments.
	struct GroundInterval {
		Vec2i64	  from;
		Vec2i64	  to;
		EdgeParam fromAt;
		EdgeParam toAt;

		bool operator==(const GroundInterval& other) const { return from == other.from && to == other.to; }
	};

	// Working storage for groundBoundaries, reused across calls.
	struct GroundBoundaryScratch {
		struct Event {
			EdgeParam	 at;
			int			 kind = 0;
			std::int32_t ring = 0;	 // index into `near`
			std::int32_t edge = 0;
			bool		 exact = false; // `point` is the exact crossing
			Vec2i64		 point;
		};
		struct Collinear {
			EdgeParam  lo;
			EdgeParam  hi;
			EdgeSource source;
			Vec2i64	   a;
			Vec2i64	   b;
		};
		std::vector<Event>		   events;
		std::vector<Collinear>	   collinear;
		std::vector<std::uint8_t>  inside; // per near ring
		std::vector<std::pair<EdgeSource, std::array<Vec2i64, 2>>> lines;
		std::vector<std::pair<std::int32_t, std::int32_t>>		   nodes; // RingEdgeBoxes level, index
	};

	// groundBoundaries orders crossings exactly while every ground ring it reads spans less
	// than this on each axis: two rings whose boxes meet are then closer than twice it at
	// every pair of points, so each product of two differences fits in an int64 and each
	// comparison of two quotients in an Int128.
	constexpr std::int64_t kMaxGroundExtentMm = std::int64_t{1} << 30;

		// Canonical undirected edge key over vertex indices (min, max).
		using EdgeKey = std::uint64_t;

		EdgeKey makeEdgeKey(std::uint32_t a, std::uint32_t b) {
			if (a > b) {
				std::swap(a, b);
			}
			return (static_cast<std::uint64_t>(a) << 32) | static_cast<std::uint64_t>(b);
		}

		// 2*area of a polygon ring (shoelace), exact in 128-bit: positive when it runs
		// counterclockwise.
		Int128 signedAreaDoubled(const std::vector<Vec2i64>& ring) {
			Int128 acc(0);
			const std::size_t n = ring.size();
			for (std::size_t i = 0; i < n; ++i) {
				acc = acc + cross(ring[i], ring[(i + 1) % n]);
			}
			return acc;
		}

		// Every operand groundBoundaries multiplies is a difference of two points of rings
		// whose boxes meet, each narrower than kMaxGroundExtentMm.
		constexpr std::int64_t kMaxOperandMm = 2 * kMaxGroundExtentMm;

		// The helpers groundBoundaries runs per vertex are inline: MSVC's RelWithDebInfo (/Ob1)
		// inlines nothing else.
		inline bool smallOperand(const Vec2i64& v) {
			return v.x > -kMaxOperandMm && v.x < kMaxOperandMm && v.y > -kMaxOperandMm && v.y < kMaxOperandMm;
		}

		inline std::int64_t smallCross(const Vec2i64& u, const Vec2i64& v) {
			assert(smallOperand(u) && smallOperand(v) && "groundBoundaries: points too far apart for exact ordering");
			return u.x * v.y - u.y * v.x;
		}

		inline std::int64_t smallDot(const Vec2i64& u, const Vec2i64& v) {
			assert(smallOperand(u) && smallOperand(v) && "groundBoundaries: points too far apart for exact ordering");
			return u.x * v.x + u.y * v.y;
		}

		inline bool paramLess(const EdgeParam& p, const EdgeParam& q) {
			return Int128::product(p.num, q.den) < Int128::product(q.num, p.den);
		}

		// Where the line a + t dir meets the line through p and q (not parallel to it).
		EdgeParam crossingParam(const Vec2i64& a, const Vec2i64& dir, const Vec2i64& p, const Vec2i64& q) {
			std::int64_t num = smallCross(p - a, q - p);
			std::int64_t den = smallCross(dir, q - p);
			if (den < 0) {
				num = -num;
				den = -den;
			}
			return {num, den};
		}

		inline bool boxesMeet(const Vec2i64& aLo, const Vec2i64& aHi, const Vec2i64& bLo, const Vec2i64& bHi) {
			return aLo.x <= bHi.x && bLo.x <= aHi.x && aLo.y <= bHi.y && bLo.y <= aHi.y;
		}

		// The crossing of two segments as the arrangement rounds it, whichever is given
		// first, kept inside both segments' boxes so both can end there.
		Vec2i64 roundedCrossing(const std::array<Vec2i64, 2>& s, const std::array<Vec2i64, 2>& t) {
			std::array<Vec2i64, 2> p{std::min(s[0], s[1]), std::max(s[0], s[1])};
			std::array<Vec2i64, 2> q{std::min(t[0], t[1]), std::max(t[0], t[1])};
			if (q < p) {
				std::swap(p, q);
			}
			const Vec2i64 x = intersectSegments(p[0], p[1], q[0], q[1]).point;
			const Vec2i64 lo{std::max(std::min(p[0].x, p[1].x), std::min(q[0].x, q[1].x)), std::max(std::min(p[0].y, p[1].y), std::min(q[0].y, q[1].y))};
			const Vec2i64 hi{std::min(std::max(p[0].x, p[1].x), std::max(q[0].x, q[1].x)), std::min(std::max(p[0].y, p[1].y), std::max(q[0].y, q[1].y))};
			return {std::clamp(x.x, lo.x, hi.x), std::clamp(x.y, lo.y, hi.y)};
		}

		constexpr int kFlip			= 0;
		constexpr int kExcludeStart = 1;
		constexpr int kExcludeEnd	= 2;

		// A face of the arrangement: the triangles one flood fill reaches without
		// crossing a constraint. `blockedRings` are the indices of the blocked rings
		// whose parity holds it, ascending.
		struct MeshFace {
			bool					  touchesFrame = false; // unbounded: outside every ring
			bool					  reached	   = false;
			bool					  inBounds	   = false;
			std::vector<std::int32_t> blockedRings;
			std::int64_t			  blocker = kNoBlocker;
			std::int64_t			  opening = kNoOpening;
		};

		// An arrangement segment's tag: its ring and edge, so coincident edges of two
		// rings with one provenance stay two sources.
		std::int64_t ringEdgeTag(std::int32_t ring, std::int32_t edge) {
			return (static_cast<std::int64_t>(ring) << 32) | static_cast<std::int64_t>(edge);
		}

		std::int32_t tagRing(std::int64_t tag) {
			return static_cast<std::int32_t>(tag >> 32);
		}

		// The cover across an arrangement edge: every blocked ring with an odd count of
		// edges on it toggles, and ground toggles on an odd count of ground edges (each
		// ground piece is a boundary interval of one edge, so crossing it changes ground).
		// `sources` is ascending, so one ring's edges are adjacent.
		void crossEdge(const MeshFace& from, const std::vector<std::int64_t>& sources, const std::vector<const NavInputPolygon*>& rings, MeshFace& into) {
			into.inBounds	  = from.inBounds;
			into.blockedRings = from.blockedRings;
			int boundsCount	  = 0;
			for (std::size_t i = 0; i < sources.size();) {
				const std::int32_t ring = tagRing(sources[i]);
				std::size_t		   end	= i + 1;
				while (end < sources.size() && tagRing(sources[end]) == ring) {
					++end;
				}
				const bool odd = (end - i) % 2 == 1;
				i			   = end;
				if (!rings[static_cast<std::size_t>(ring)]->blocked) {
					boundsCount += odd ? 1 : 0;
					continue;
				}
				if (!odd) {
					continue;
				}
				auto at = std::lower_bound(into.blockedRings.begin(), into.blockedRings.end(), ring);
				if (at != into.blockedRings.end() && *at == ring) {
					into.blockedRings.erase(at);
				} else {
					into.blockedRings.insert(at, ring);
				}
			}
			if (boundsCount % 2 == 1) {
				into.inBounds = !into.inBounds;
			}
		}

		// Whether crossing from `from` over an edge with these sources gives what `into`
		// already holds.
		[[maybe_unused]] bool agreesAcross(const MeshFace& from, const std::vector<std::int64_t>& sources, const std::vector<const NavInputPolygon*>& rings,
										   const MeshFace& into) {
			MeshFace across;
			crossEdge(from, sources, rings, across);
			return across.inBounds == into.inBounds && across.blockedRings == into.blockedRings;
		}

	SampleRing sampleRing(const NavInputPolygon& poly) {
		SampleRing r;
		r.ring3.reserve(poly.ring.size());
		for (const Vec2i64& p : poly.ring) {
			r.ring3.push_back(p * 3);
		}
		r.lo3 = r.ring3.front();
		r.hi3 = r.ring3.front();
		for (const Vec2i64& p : r.ring3) {
			r.lo3 = {std::min(r.lo3.x, p.x), std::min(r.lo3.y, p.y)};
			r.hi3 = {std::max(r.hi3.x, p.x), std::max(r.hi3.y, p.y)};
		}
		r.blocked		 = poly.blocked;
		r.provenance	 = poly.provenanceId;
		r.opening		 = poly.openingId;
		r.holeCapable	   = poly.holeCapable;
		r.coverOnly		   = poly.coverOnly;
		const Int128 area2 = signedAreaDoubled(poly.ring);
		r.areaDoubledAbs   = area2.sign() < 0 ? -area2 : area2;
		r.counterClockwise = area2.sign() > 0;
		return r;
	}

	FaceTags classifyCover(const std::vector<const SampleRing*>& containing) {
		// Smallest area first; equal areas by content.
		return nav::classifyCover(containing, [](const SampleRing& a, const SampleRing& b) {
			if (a.areaDoubledAbs != b.areaDoubledAbs) {
				return a.areaDoubledAbs < b.areaDoubledAbs;
			}
			return std::tie(a.provenance, a.opening, a.ring3) < std::tie(b.provenance, b.opening, b.ring3);
		});
	}

	RingEdgeBoxes ringEdgeBoxes(const std::vector<Vec2i64>& outline) {
		RingEdgeBoxes	  out;
		const std::size_t corners = outline.size();
		for (std::size_t first = 0; first < corners; first += kRingEdgeRun) {
			std::array<Vec2i64, 2> box{outline[first], outline[first]};
			const std::size_t	   last = std::min(first + kRingEdgeRun, corners);
			for (std::size_t corner = first + 1; corner <= last; ++corner) {
				const Vec2i64& point = outline[corner % corners];
				box					 = {Vec2i64{std::min(box[0].x, point.x), std::min(box[0].y, point.y)}, Vec2i64{std::max(box[1].x, point.x), std::max(box[1].y, point.y)}};
			}
			out.boxes.push_back(box);
		}
		out.levelStart.push_back(0);
		std::size_t below = out.boxes.size();
		while (below > 1) {
			const std::size_t from = static_cast<std::size_t>(out.levelStart.back());
			out.levelStart.push_back(static_cast<std::int32_t>(out.boxes.size()));
			for (std::size_t i = 0; i < below; i += 2) {
				std::array<Vec2i64, 2> box = out.boxes[from + i];
				if (i + 1 < below) {
					const std::array<Vec2i64, 2> other = out.boxes[from + i + 1];
					box = {Vec2i64{std::min(box[0].x, other[0].x), std::min(box[0].y, other[0].y)}, Vec2i64{std::max(box[1].x, other[1].x), std::max(box[1].y, other[1].y)}};
				}
				out.boxes.push_back(box);
			}
			below = (below + 1) / 2;
		}
		return out;
	}

	GroundRing groundRing(const std::vector<Vec2i64>& outline, const RingEdgeBoxes& edgeBoxes, RingId id) {
		GroundRing g;
		g.outline	= &outline;
		g.edgeBoxes = &edgeBoxes;
		g.lo		= outline.front();
		g.hi		= outline.front();
		for (const Vec2i64& p : outline) {
			g.lo = {std::min(g.lo.x, p.x), std::min(g.lo.y, p.y)};
			g.hi = {std::max(g.hi.x, p.x), std::max(g.hi.y, p.y)};
		}
		g.counterClockwise = signedAreaDoubled(outline).sign() > 0;
		g.id			   = id;
		return g;
	}

	// Each other ring's inside flag is read at the point just off the edge's outer side:
	// the edge's line moved outward by an infinitesimal d, walked from far behind its start.
	// A ring edge crosses that line where one end lies strictly outward of the edge's line
	// and the other does not (on the line counts as inward), at the place its own line meets
	// the edge's; an end on the line is that place exactly. So a vertex of another outline
	// on the edge with both its edges outward is two crossings at one place and changes
	// nothing (a tangent touch), with one outward it is one crossing, and with neither none;
	// an edge lying along the line crosses nothing. The flag at a stretch is the parity of
	// the crossings before it, and every stretch between crossings is an open set, so no
	// point an exact test could read differently (which decides only points
	// on an outline) lies in one.
	// The boundary intervals of edge `edge` of `ring`, in order along it, given every other
	// ground ring whose box meets the edge's box (`near` may hold `ring` itself and rings
	// that do not meet it). Where another ring's edge runs along this one with its inside
	// on the same side, the shared stretch is input once, by the lower EdgeSource.
	void groundBoundaries(const GroundRing& ring, std::int32_t edge, const std::vector<GroundRing>& near, GroundBoundaryScratch& scratch,
						  std::vector<GroundInterval>& out) {
		out.clear();
		const std::vector<Vec2i64>& outline = *ring.outline;
		const Vec2i64				a		= outline[static_cast<std::size_t>(edge)];
		const Vec2i64				b		= outline[(static_cast<std::size_t>(edge) + 1) % outline.size()];
		if (a == b) {
			return;
		}
		const Vec2i64	   dir	 = b - a;
		const int		   outer = ring.counterClockwise ? -1 : 1; // sign of cross(dir, p - a) outside the ring
		const std::int64_t len2	 = smallDot(dir, dir);
		const Vec2i64	   lo{std::min(a.x, b.x), std::min(a.y, b.y)};
		const Vec2i64	   hi{std::max(a.x, b.x), std::max(a.y, b.y)};
		const EdgeSource   self{ring.id, edge};
		const EdgeParam	   zero{0, 1};
		const EdgeParam	   one{1, 1};
		auto			   onLine = [&](const Vec2i64& p) { return EdgeParam{smallDot(p - a, dir), len2}; };

		std::vector<GroundBoundaryScratch::Event>&	   events	 = scratch.events;
		std::vector<GroundBoundaryScratch::Collinear>& collinear = scratch.collinear;
		std::vector<std::uint8_t>&					   inside	 = scratch.inside;
		events.clear();
		collinear.clear();
		inside.assign(near.size(), 0);
		int excluded = 0;
		// A ring edge's end lies outward of the line (1), on it (0), or inward (-1).
		auto side = [&](const Vec2i64& point) {
			const std::int64_t across = outer * smallCross(dir, point - a);
			return across > 0 ? 1 : (across < 0 ? -1 : 0);
		};
		// Outward lies toward lower x where outwardLeft holds and toward higher y where outwardUp
		// does, which picks the corners of a box lying farthest outward and farthest inward.
		const bool outwardLeft = outer * dir.y > 0;
		const bool outwardUp   = outer * dir.x > 0;

		auto readEdge = [&](std::size_t nearIndex, const GroundRing& other, std::int32_t ringEdge, const Vec2i64& start, const Vec2i64& end, int startSide, int endSide) {
			if (startSide == 0 && endSide == 0) {
				const EdgeParam	 startAlong = onLine(start);
				const EdgeParam	 endAlong	= onLine(end);
				const bool		 startFirst = paramLess(startAlong, endAlong);
				const EdgeParam	 from		= startFirst ? startAlong : endAlong;
				const EdgeParam	 to			= startFirst ? endAlong : startAlong;
				const EdgeSource source{other.id, ringEdge};
				collinear.push_back({from, to, source, start, end});
				// Inside on the same side: the stretch both run along is input once.
				const int otherOuter = (other.counterClockwise ? -1 : 1) * (smallDot(end - start, dir) > 0 ? 1 : -1);
				if (otherOuter == outer && source < self && paramLess(from, one) && paramLess(zero, to)) {
					if (from.num <= 0) {
						++excluded;
					} else {
						events.push_back({from, kExcludeStart, static_cast<std::int32_t>(nearIndex), ringEdge, true, startFirst ? start : end});
					}
					if (paramLess(to, one)) {
						events.push_back({to, kExcludeEnd, static_cast<std::int32_t>(nearIndex), ringEdge, true, startFirst ? end : start});
					}
				}
				return;
			}
			if ((startSide > 0) == (endSide > 0)) {
				return;
			}
			GroundBoundaryScratch::Event event;
			event.kind = kFlip;
			event.ring = static_cast<std::int32_t>(nearIndex);
			event.edge = ringEdge;
			if (startSide == 0 || endSide == 0) {
				event.exact = true;
				event.point = startSide == 0 ? start : end;
				event.at	= onLine(event.point);
			} else {
				event.at = crossingParam(a, dir, start, end);
			}
			if (event.at.num <= 0) {
				inside[nearIndex] ^= 1;
			} else if (event.at.num < event.at.den) {
				events.push_back(event);
			}
		};
		std::vector<std::pair<std::int32_t, std::int32_t>>& nodes = scratch.nodes;
		for (std::size_t k = 0; k < near.size(); ++k) {
			const GroundRing& other = near[k];
			if (other.id == ring.id || !boxesMeet(lo, hi, other.lo, other.hi) || other.outline->size() < 3) {
				continue;
			}
			const std::vector<Vec2i64>& ring2	= *other.outline;
			const std::size_t			corners = ring2.size();
			const RingEdgeBoxes&		tree	= *other.edgeBoxes;
			// A run of edges whose box lies wholly on one side of the line, or wholly at or past
			// b along it, crosses nothing before b; one wholly at or behind a crosses the line
			// only before a, as many times, mod 2, as its two ends differ in lying outward.
			nodes.clear();
			nodes.push_back({static_cast<std::int32_t>(tree.levelStart.size()) - 1, 0});
			while (!nodes.empty()) {
				const auto [level, index] = nodes.back();
				nodes.pop_back();
				const std::array<Vec2i64, 2>& box = tree.boxes[static_cast<std::size_t>(tree.levelStart[static_cast<std::size_t>(level)] + index)];
				const Vec2i64				  farOut{outwardLeft ? box[0].x : box[1].x, outwardUp ? box[1].y : box[0].y};
				const Vec2i64				  farIn{outwardLeft ? box[1].x : box[0].x, outwardUp ? box[0].y : box[1].y};
				const Vec2i64				  farBack{dir.x > 0 ? box[0].x : box[1].x, dir.y > 0 ? box[0].y : box[1].y};
				const Vec2i64				  farOn{dir.x > 0 ? box[1].x : box[0].x, dir.y > 0 ? box[1].y : box[0].y};
				if (side(farIn) > 0 || side(farOut) < 0 || smallDot(farBack - a, dir) >= len2) {
					continue;
				}
				const std::size_t firstEdge = (static_cast<std::size_t>(index) << level) * kRingEdgeRun;
				const std::size_t lastEdge	= std::min((static_cast<std::size_t>(index + 1) << level) * kRingEdgeRun, corners);
				if (smallDot(farOn - a, dir) <= 0) {
					inside[k] ^= (side(ring2[firstEdge]) > 0) != (side(ring2[lastEdge % corners]) > 0) ? 1 : 0;
					continue;
				}
				if (level > 0) {
					const std::int32_t below = tree.levelStart[static_cast<std::size_t>(level)] - tree.levelStart[static_cast<std::size_t>(level - 1)];
					if (2 * index + 1 < below) {
						nodes.push_back({level - 1, 2 * index + 1});
					}
					nodes.push_back({level - 1, 2 * index});
					continue;
				}
				int sideOfStart = side(ring2[firstEdge]);
				for (std::size_t i = firstEdge; i < lastEdge; ++i) {
					const Vec2i64& start	 = ring2[i];
					const Vec2i64& end		 = ring2[(i + 1) % corners];
					const int	   sideOfEnd = side(end);
					if (start != end) {
						readEdge(k, other, static_cast<std::int32_t>(i), start, end, sideOfStart, sideOfEnd);
					}
					sideOfStart = sideOfEnd;
				}
			}
		}
		int insideCount = 0;
		for (std::uint8_t flag : inside) {
			insideCount += flag;
		}
		std::sort(events.begin(), events.end(), [](const auto& x, const auto& y) { return paramLess(x.at, y.at); });

		// The interval end at the events [begin, end), all at one place: the exact point if
		// one is known, else the crossing of the two lowest lines through it (each line by
		// the lowest ground edge on it), which every edge ending there picks alike.
		auto endAt = [&](std::size_t begin, std::size_t end) {
			for (std::size_t i = begin; i < end; ++i) {
				if (events[i].exact) {
					return events[i].point;
				}
			}
			std::vector<std::pair<EdgeSource, std::array<Vec2i64, 2>>>& lines = scratch.lines;
			lines.clear();
			lines.push_back({self, {a, b}});
			for (const GroundBoundaryScratch::Collinear& c : collinear) {
				if (!paramLess(events[begin].at, c.lo) && !paramLess(c.hi, events[begin].at) && c.source < lines.front().first) {
					lines.front() = {c.source, {c.a, c.b}};
				}
			}
			for (std::size_t i = begin; i < end; ++i) {
				const std::vector<Vec2i64>& ring2 = *near[static_cast<std::size_t>(events[i].ring)].outline;
				const Vec2i64				p	  = ring2[static_cast<std::size_t>(events[i].edge)];
				const Vec2i64				q	  = ring2[(static_cast<std::size_t>(events[i].edge) + 1) % ring2.size()];
				const EdgeSource			source{near[static_cast<std::size_t>(events[i].ring)].id, events[i].edge};
				bool						joined = false;
				for (std::size_t l = 1; l < lines.size() && !joined; ++l) {
					const std::array<Vec2i64, 2>& s = lines[l].second;
					if (orientation(s[0], s[1], p) == Orientation::Collinear && orientation(s[0], s[1], q) == Orientation::Collinear) {
						joined = true;
						if (source < lines[l].first) {
							lines[l] = {source, {p, q}};
						}
					}
				}
				if (!joined) {
					lines.push_back({source, {p, q}});
				}
			}
			std::sort(lines.begin(), lines.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
			assert(lines.size() >= 2 && "groundBoundaries: an interval ends where no other line crosses");
			return roundedCrossing(lines[0].second, lines[1].second);
		};

		bool		   open = insideCount == 0 && excluded == 0;
		GroundInterval current;
		current.from   = a;
		current.fromAt = zero;
		for (std::size_t i = 0; i < events.size();) {
			std::size_t j = i;
			for (; j < events.size() && paramEqual(events[j].at, events[i].at); ++j) {
				const GroundBoundaryScratch::Event& ev = events[j];
				if (ev.kind == kFlip) {
					std::uint8_t& flag = inside[static_cast<std::size_t>(ev.ring)];
					insideCount += flag != 0 ? -1 : 1;
					flag ^= 1;
				} else {
					excluded += ev.kind == kExcludeStart ? 1 : -1;
				}
			}
			const bool now = insideCount == 0 && excluded == 0;
			if (now != open) {
				const Vec2i64 x = endAt(i, j);
				if (open) {
					current.to	 = x;
					current.toAt = events[i].at;
					if (current.from != current.to) {
						out.push_back(current);
					}
				} else {
					current.from   = x;
					current.fromAt = events[i].at;
				}
				open = now;
			}
			i = j;
		}
		if (open) {
			current.to	 = b;
			current.toAt = one;
			if (current.from != current.to) {
				out.push_back(current);
			}
		}
	}

	// Each segment with the ring and edge it comes from: a blocked ring's every edge, and a ground ring's boundary
	// intervals. Rings under three vertices add nothing.
	void ringSegments(const std::vector<const NavInputPolygon*>& rings, std::vector<std::pair<EdgeSource, std::array<Vec2i64, 2>>>& out) {
		out.clear();
		std::vector<GroundRing>	   ground;
		std::vector<RingEdgeBoxes> edgeBoxes;
		edgeBoxes.reserve(rings.size());
		for (std::size_t r = 0; r < rings.size(); ++r) {
			if (!rings[r]->blocked && rings[r]->ring.size() >= 3) {
				edgeBoxes.push_back(ringEdgeBoxes(rings[r]->ring));
				ground.push_back(groundRing(rings[r]->ring, edgeBoxes.back(), static_cast<RingId>(r)));
			}
		}
		GroundBoundaryScratch		scratch;
		std::vector<GroundInterval> intervals;
		std::size_t					nextGround = 0;
		for (std::size_t r = 0; r < rings.size(); ++r) {
			const std::vector<Vec2i64>& ring = rings[r]->ring;
			if (ring.size() < 3) {
				continue;
			}
			const RingId id = static_cast<RingId>(r);
			if (rings[r]->blocked) {
				for (std::size_t i = 0; i < ring.size(); ++i) {
					if (ring[i] != ring[(i + 1) % ring.size()]) {
						out.push_back({{id, static_cast<std::int32_t>(i)}, {ring[i], ring[(i + 1) % ring.size()]}});
					}
				}
				continue;
			}
			const GroundRing& self = ground[nextGround++];
			for (std::int32_t i = 0; i < static_cast<std::int32_t>(ring.size()); ++i) {
				groundBoundaries(self, i, ground, scratch, intervals);
				for (const GroundInterval& iv : intervals) {
					out.push_back({{id, i}, {iv.from, iv.to}});
				}
			}
		}
	}

	} // namespace

	NavMesh buildNavMesh(const NavMeshInput& input) {
		NavMesh result;

		// Blocked rings as classification reads them, by input index; each carries its
		// belief tags (provenanceId/openingId) so a face inside it inherits them.
		std::vector<const NavInputPolygon*> rings;
		std::vector<SampleRing>				blockedRings(input.polygons.size());
		bool								anyBounds = false;
		for (const NavInputPolygon& poly : input.polygons) {
			assert(poly.blockerGroup.empty() != isBlockerGroupTag(poly.provenanceId));
			if (poly.ring.size() >= 3) {
				if (poly.blocked) {
					blockedRings[rings.size()] = sampleRing(poly);
					if (!poly.blockerGroup.empty()) {
						result.blockerGroups[poly.provenanceId] = poly.blockerGroup;
					}
				} else {
					anyBounds = true;
				}
			}
			rings.push_back(&poly);
		}
		if (!anyBounds) {
			return result; // no walkable bounds -> empty mesh
		}

		// 1. Arrange every blocked ring edge and every ground ring edge's boundary intervals,
		// tagging each segment with its ring and edge. The arrangement splits edges at every
		// crossing and touch and merges overlaps, so its edges form a planar straight-line
		// graph, and every ground piece in it is the union of the ground rings' boundary.
		std::vector<std::pair<EdgeSource, std::array<Vec2i64, 2>>> pieces;
		ringSegments(rings, pieces);
		std::vector<InputSegment> segments;
		for (const auto& [source, ends] : pieces) {
			segments.push_back({ends[0], ends[1], ringEdgeTag(source.ring, source.edge)});
		}
		const Arrangement arrangement = buildArrangement(segments);
		result.vertices				  = arrangement.vertices;

		// 2. Triangulate the whole arrangement at once: a constrained Delaunay
		// triangulation of its vertices with every arrangement edge as a constraint.
		// Faces are never triangulated one at a time, so a weakly simple face (a pinch
		// vertex, holes touching each other or the border at one point) or a face with
		// hundreds of holes needs nothing special, and no face can fail and drop out.
		std::vector<std::array<std::uint32_t, 2>> constraints;
		constraints.reserve(arrangement.edges.size());
		for (const ArrangementEdge& ae : arrangement.edges) {
			constraints.push_back({static_cast<std::uint32_t>(ae.from), static_cast<std::uint32_t>(ae.to)});
		}
		const ConstrainedDelaunay cdt = buildConstrainedDelaunay(arrangement.vertices, constraints);

		// 3. Faces. Flood fill across unconstrained edges: each fill is one face of the
		// arrangement. The fill that reaches the frame is the unbounded face, outside
		// every ring.
		const std::int32_t		  cdtCount = static_cast<std::int32_t>(cdt.triangles.size());
		std::vector<std::int32_t> faceOf(static_cast<std::size_t>(cdtCount), -1);
		std::vector<MeshFace>	  faces;
		std::vector<std::int32_t> fill;
		for (std::int32_t seed = 0; seed < cdtCount; ++seed) {
			if (faceOf[static_cast<std::size_t>(seed)] >= 0) {
				continue;
			}
			const std::int32_t f = static_cast<std::int32_t>(faces.size());
			MeshFace		   face;
			faceOf[static_cast<std::size_t>(seed)] = f;
			fill.push_back(seed);
			while (!fill.empty()) {
				const std::int32_t t = fill.back();
				fill.pop_back();
				const CdtTriangle& tri = cdt.triangles[static_cast<std::size_t>(t)];
				for (int e = 0; e < 3; ++e) {
					face.touchesFrame = face.touchesFrame || tri.v[e] >= cdt.frameStart;
					const std::int32_t nb = tri.neighbor[e];
					if (nb >= 0 && tri.constraint[e] < 0 && faceOf[static_cast<std::size_t>(nb)] < 0) {
						faceOf[static_cast<std::size_t>(nb)] = f;
						fill.push_back(nb);
					}
				}
			}
			faces.push_back(face);
		}

		// 4. Classify each face by ring parity, flooded from the unbounded face: crossing
		// an arrangement edge toggles each ring with an odd count of edges on it. This is
		// the arrangement's own topology, so a face beside an edge that snap rounding bent
		// off its input line is classified as the patched mesh classifies it, where an
		// exact sample of the input rings would read the other side. Faces outside every
		// walkable bound are discarded.
		// In-bounds faces are KEPT whether or not they sit inside a blocked ring: the
		// whole region is triangulated, wall interiors included, so a belief query can
		// optimistically path through an unseen wall. classifyCover holds the rule.
		std::vector<std::uint8_t> crossed(static_cast<std::size_t>(cdtCount), 0);
		for (std::int32_t t = 0; t < cdtCount; ++t) {
			MeshFace& face = faces[static_cast<std::size_t>(faceOf[static_cast<std::size_t>(t)])];
			if (face.touchesFrame) {
				face.reached						   = true;
				crossed[static_cast<std::size_t>(t)] = 1;
				fill.push_back(t);
			}
		}
		while (!fill.empty()) {
			const std::int32_t t = fill.back();
			fill.pop_back();
			const CdtTriangle& tri	= cdt.triangles[static_cast<std::size_t>(t)];
			const MeshFace&	   from = faces[static_cast<std::size_t>(faceOf[static_cast<std::size_t>(t)])];
			for (int e = 0; e < 3; ++e) {
				const std::int32_t nb = tri.neighbor[e];
				if (nb < 0) {
					continue;
				}
				MeshFace&		   into = faces[static_cast<std::size_t>(faceOf[static_cast<std::size_t>(nb)])];
				const std::int32_t c	= tri.constraint[e];
				if (!into.reached) {
					into.reached = true;
					crossEdge(from, arrangement.edges[static_cast<std::size_t>(c)].provenance, rings, into);
				} else {
					assert((c < 0 ? &into == &from : agreesAcross(from, arrangement.edges[static_cast<std::size_t>(c)].provenance, rings, into)) &&
						   "buildNavMesh: ring parity disagrees around a face");
				}
				if (crossed[static_cast<std::size_t>(nb)] == 0) {
					crossed[static_cast<std::size_t>(nb)] = 1;
					fill.push_back(nb);
				}
			}
		}
		std::vector<const SampleRing*> containing;
		for (MeshFace& face : faces) {
			if (!face.inBounds) {
				continue;
			}
			containing.clear();
			for (std::int32_t r : face.blockedRings) {
				containing.push_back(&blockedRings[static_cast<std::size_t>(r)]);
			}
			const FaceTags tags = classifyCover(containing);
			face.blocker		= tags.blocker;
			face.opening		= tags.opening;
		}

		// 5. Keep the in-bounds faces' triangles (floor AND wall interiors), copying each
		// face's belief tags onto its triangles. The CDT emits CCW triangles, and none
		// kept touches a frame corner, so every vertex index is an arrangement vertex.
		std::vector<std::int32_t> keptIndex(static_cast<std::size_t>(cdtCount), -1);
		for (std::int32_t t = 0; t < cdtCount; ++t) {
			const MeshFace& face = faces[static_cast<std::size_t>(faceOf[static_cast<std::size_t>(t)])];
			if (!face.inBounds) {
				continue;
			}
			keptIndex[static_cast<std::size_t>(t)] = static_cast<std::int32_t>(result.triangles.size());
			NavTriangle nt;
			nt.v			  = cdt.triangles[static_cast<std::size_t>(t)].v;
			nt.neighbor		  = {-1, -1, -1};
			nt.edgeOpening	  = {kNoOpening, kNoOpening, kNoOpening};
			nt.faceBlocker	  = face.blocker;
			nt.faceOpening	  = face.opening;
			result.triangles.push_back(nt);
		}

		// 6. Adjacency, straight from the CDT. A neighbor in a
		// discarded face becomes a mesh boundary. Floor and wall faces share their band
		// edges and so stay linked -- that link is what lets a belief query traverse INTO
		// an unseen wall. Truth/belief gating then happens in the path query, not the
		// topology: the mesh is one connected graph, the filter decides which edges to
		// cross.
		for (std::int32_t t = 0; t < cdtCount; ++t) {
			const std::int32_t kept = keptIndex[static_cast<std::size_t>(t)];
			if (kept < 0) {
				continue;
			}
			const CdtTriangle& tri = cdt.triangles[static_cast<std::size_t>(t)];
			NavTriangle&	   nt  = result.triangles[static_cast<std::size_t>(kept)];
			for (int e = 0; e < 3; ++e) {
				if (tri.neighbor[e] >= 0) {
					nt.neighbor[e] = keptIndex[static_cast<std::size_t>(tri.neighbor[e])];
				}
			}
		}

		// 7. Door tagging. Each portal's (a, b) endpoints are exact mesh vertices;
		// map a position to its vertex index, then tag the triangle edge(s) whose
		// canonical vertex pair matches. Both triangles sharing an interior portal
		// edge get the tag (openingId and clearWidthMm: the width filter gates a door
		// crossing by the latter, since a door span is faceBlocker>0, not a common-
		// knowledge obstacle, so the Demyen widths below never see the door gap).
		if (!input.doors.empty()) {
			std::map<Vec2i64, std::uint32_t> vertexIndex;
			for (std::size_t i = 0; i < result.vertices.size(); ++i) {
				vertexIndex.emplace(result.vertices[i], static_cast<std::uint32_t>(i));
			}
			struct PortalTag {
				std::int64_t openingId	  = kNoOpening;
				std::int64_t clearWidthMm = kUnconstrainedWidth;
			};
			std::unordered_map<EdgeKey, PortalTag> portalEdges;
			portalEdges.reserve(input.doors.size());
			for (const DoorPortal& door : input.doors) {
				auto ia = vertexIndex.find(door.a);
				auto ib = vertexIndex.find(door.b);
				if (ia == vertexIndex.end() || ib == vertexIndex.end()) {
					continue; // portal endpoint not a mesh vertex; cannot tag
				}
				portalEdges.emplace(makeEdgeKey(ia->second, ib->second), PortalTag{door.openingId, door.clearWidthMm});
			}
			for (NavTriangle& tri : result.triangles) {
				for (int e = 0; e < 3; ++e) {
					const EdgeKey key = makeEdgeKey(tri.v[e], tri.v[(e + 1) % 3]);
					auto		  it  = portalEdges.find(key);
					if (it != portalEdges.end()) {
						tri.edgeOpening[e]	  = it->second.openingId;
						tri.edgeClearWidthMm[e] = it->second.clearWidthMm;
					}
				}
			}
		}

		// 8. Corridor widths for every triangle and apex, uncapped. They need the
		// finished adjacency and face tags.
		{
			const NavView view = navView(result);
			WidthSearch	  search;
			search.visited.growTo(result.triangles.size());
			for (std::int32_t ti = 0; ti < static_cast<std::int32_t>(result.triangles.size()); ++ti) {
				NavTriangle& tri = result.triangles[static_cast<std::size_t>(ti)];
				for (int apex = 0; apex < 3; ++apex) {
					storeCorridorWidths(tri, apex, corridor::storedWidths(view, search, ti, apex, kUnconstrainedWidth));
				}
			}
		}

		return result;
	}

	std::int32_t locateTriangle(const NavMesh& mesh, const Vec2i64& p) {
		std::int32_t		   best = -1;
		std::array<Vec2i64, 3> bestCorners;
		for (std::size_t at = 0; at < mesh.triangles.size(); ++at) {
			const NavTriangle&	   tri = mesh.triangles[at];
			std::array<Vec2i64, 3> corners{mesh.vertices[tri.v[0]], mesh.vertices[tri.v[1]], mesh.vertices[tri.v[2]]};
			if (orientation(corners[0], corners[1], p) == Orientation::Clockwise || orientation(corners[1], corners[2], p) == Orientation::Clockwise ||
				orientation(corners[2], corners[0], p) == Orientation::Clockwise) {
				continue;
			}
			std::sort(corners.begin(), corners.end());
			if (best < 0 || corners < bestCorners) {
				best		= static_cast<std::int32_t>(at);
				bestCorners = corners;
			}
		}
		return best;
	}

	NavView navView(const NavMesh& mesh) {
		NavView view;
		view.triangles.of(mesh.triangles);
		view.mesh = &mesh;
		return view;
	}

	template class PathSearch<NavView>;

	std::int32_t standingTriangle(const NavView& mesh, const Vec2i64& p, const BeliefFilter& belief) {
		return search::standingOn(mesh.resolved(), p, belief);
	}

	PathResult pathThrough(const NavView& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief) {
		return search::pathOver(mesh.resolved(), start, goal, agentRadiusMm, belief);
	}
	PathResult pathThrough(const NavMesh& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief) {
		return pathThrough(navView(mesh), start, goal, agentRadiusMm, belief);
	}

} // namespace geometry::nav
