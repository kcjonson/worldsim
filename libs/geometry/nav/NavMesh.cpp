#include "NavMesh.h"

#include "../arrangement/Arrangement.h"
#include "../core/Int128.h"
#include "../predicates/Predicates.h"
#include "../triangulation/ConstrainedDelaunay.h"
#include "CorridorWidth.h"
#include "PathQuery.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <map>
#include <span>
#include <unordered_map>
#include <tuple>
#include <utility>
#include <vector>

namespace geometry::nav {

	namespace {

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

		// Common-knowledge obstacles for the stored corridor widths: water and placed obstacles
		// (faceBlocker < 0). Walls (faceBlocker > 0) depend on belief: the all-walls width
		// counts every one, and a path query measures the walls its belief holds (PathQuery.cpp)
		// with the same search.
		bool isCommonKnowledgeBlocked(std::int64_t faceBlocker) {
			return faceBlocker < 0 && faceBlocker != kNoBlocker;
		}

	} // namespace

	CorridorWidths corridorWidthMm(const NavView& viewIn, WidthSearch& search, std::int32_t ti, int apex, std::int64_t maxClearanceMm) {
		const NavView view = viewIn.resolved();
		search.visited.growTo(static_cast<std::size_t>(view.triangleSlots()));
		auto restamp = [&search] {
			// A wrapped stamp would match marks left by searches long ago.
			if (++search.stamp == 0) {
				search.visited.zero();
				search.stamp = 1;
			}
		};
		auto firstVisit = [&search](std::int32_t t) {
			std::uint32_t& mark  = search.visited[static_cast<std::size_t>(t)];
			const bool	   fresh = mark != search.stamp;
			mark				 = search.stamp;
			return fresh;
		};
		// The two predicates differ only on wall faces: a search that reads none gives both.
		bool readWall  = false;
		auto everyWall = [&view, &readWall](std::int32_t triangle) {
			const NavTriangle& tri = view.triangle(triangle);
			readWall			   = readWall || tri.faceBlocker > 0;
			return tri.faceBlocker != kNoBlocker;
		};
		restamp();
		const corridor::Width allWalls = corridor::widthAt(view, everyWall, firstVisit, ti, apex, maxClearanceMm);
		CorridorWidths		  widths;
		widths.allWalls = allWalls.mm;
		if (allWalls.face == corridor::kOutsideMesh) {
			widths.allWallsBlocker = kMeshEdgeBlocker;
		} else if (allWalls.face != corridor::kNoFace) {
			const NavTriangle& setter = view.triangle(allWalls.face);
			widths.allWallsBlocker	  = setter.faceBlocker;
			widths.allWallsDoor		  = setter.faceOpening != kNoOpening;
		}
		corridor::anyAroundVertex(view, ti, view.triangle(ti).v[static_cast<std::size_t>(apex)], [&](std::int32_t triangle) {
			const NavTriangle& face = view.triangle(triangle);
			if (face.faceBlocker <= 0) {
				return false;
			}
			if (face.faceOpening != kNoOpening || (widths.apexWall != kNoBlocker && widths.apexWall != face.faceBlocker)) {
				widths.apexWall = kMixedWallsBlocker;
				return true;
			}
			widths.apexWall = face.faceBlocker;
			return false;
		});
		widths.commonKnowledge = widths.allWalls;
		if (readWall) {
			auto blocked = [&view](std::int32_t triangle) { return isCommonKnowledgeBlocked(view.triangle(triangle).faceBlocker); };
			restamp();
			widths.commonKnowledge = corridor::widthAt(view, blocked, firstVisit, ti, apex, maxClearanceMm).mm;
		}
		return widths;
	}

	bool storesCorridorWidths(const NavTriangle& t, int apex, const CorridorWidths& widths) {
		const auto i	= static_cast<std::size_t>(apex);
		const bool door = (t.wallWidthBlockerIsDoor & (1U << static_cast<unsigned>(apex))) != 0;
		return t.edgePairWidthMm[i] == widths.commonKnowledge && t.edgePairWallWidthMm[i] == widths.allWalls &&
			   t.edgePairWallWidthBlocker[i] == widths.allWallsBlocker && door == widths.allWallsDoor && t.apexWallBlocker[i] == widths.apexWall;
	}

	bool storeCorridorWidths(NavTriangle& t, int apex, const CorridorWidths& widths) {
		if (storesCorridorWidths(t, apex, widths)) {
			return false;
		}
		const auto	  i	  = static_cast<std::size_t>(apex);
		const auto	  bit = static_cast<std::uint8_t>(1U << static_cast<unsigned>(apex));
		t.edgePairWidthMm[i]		  = widths.commonKnowledge;
		t.edgePairWallWidthMm[i]	  = widths.allWalls;
		t.edgePairWallWidthBlocker[i] = widths.allWallsBlocker;
		t.apexWallBlocker[i]		  = widths.apexWall;
		t.wallWidthBlockerIsDoor	  = static_cast<std::uint8_t>(widths.allWallsDoor ? (t.wallWidthBlockerIsDoor | bit) : (t.wallWidthBlockerIsDoor & ~bit));
		return true;
	}

	std::uint64_t nextMeshGeneration() {
		static std::atomic<std::uint64_t> next{1};
		return next.fetch_add(1, std::memory_order_relaxed);
	}

	NavView navView(const NavMesh& mesh) {
		NavView view;
		view.vertices.of(mesh.vertices);
		view.triangles.of(mesh.triangles);
		view.owner			 = &mesh;
		view.locateIn		 = [](const void* owner, const Vec2i64& p) { return locateTriangle(*static_cast<const NavMesh*>(owner), p); };
		view.componentsIn	 = [](const void*) -> const MeshComponents* { return nullptr; };
		view.widthsCurrentIn = [](const void*) { return true; };
		view.epochIn		 = [](const void* owner) { return static_cast<const NavMesh*>(owner)->generation; };
		view.resolveIn		 = [](const void* owner, NavView& v) {
			const NavMesh& m = *static_cast<const NavMesh*>(owner);
			v.vertices.of(m.vertices);
			v.triangles.of(m.triangles);
		};
		view.blockerGroupIn = [](const void* owner, std::int64_t tag) -> const std::vector<std::int64_t>* {
			const auto& groups = static_cast<const NavMesh*>(owner)->blockerGroups;
			const auto	found  = groups.find(tag);
			return found != groups.end() ? &found->second : nullptr;
		};
		return view;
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

	bool ringContainsSample(const SampleRing& r, const Vec2i64& p3) {
		return p3.x >= r.lo3.x && p3.x <= r.hi3.x && p3.y >= r.lo3.y && p3.y <= r.hi3.y &&
			   pointInPolygon(p3, r.ring3) == PointInPolygon::Inside;
	}

	bool boundsContainSample(const SampleRing& r, const Vec2i64& p3) {
		if (p3.x < r.lo3.x || p3.x >= r.hi3.x || p3.y < r.lo3.y || p3.y >= r.hi3.y) {
			return false;
		}
		// Crossing number of the ray from p + (e, e^2) along +x. An edge crosses the line
		// y = p.y + e^2 when one end is above p.y and the other is not, and the crossing
		// is right of p.x + e when it is strictly right of p.x.
		bool			  inside = false;
		const std::size_t n		 = r.ring3.size();
		for (std::size_t i = 0; i < n; ++i) {
			const Vec2i64& a = r.ring3[i];
			const Vec2i64& b = r.ring3[(i + 1) % n];
			if ((a.y > p3.y) == (b.y > p3.y)) {
				continue;
			}
			const int side = cross(b - a, p3 - a).sign();
			if ((b.y > a.y ? side > 0 : side < 0)) {
				inside = !inside;
			}
		}
		return inside;
	}

	FaceTags classifyCover(const std::vector<const SampleRing*>& containing) {
		// Smallest area first; equal areas by content.
		auto ranksBefore = [](const SampleRing& a, const SampleRing& b) {
			if (a.areaDoubledAbs != b.areaDoubledAbs) {
				return a.areaDoubledAbs < b.areaDoubledAbs;
			}
			return std::tie(a.provenance, a.opening, a.ring3) < std::tie(b.provenance, b.opening, b.ring3);
		};
		const SampleRing* solid		 = nullptr;
		const SampleRing* water		 = nullptr;
		int				  waterDepth = 0;
		for (const SampleRing* br : containing) {
			if (br->coverOnly) {
				continue;
			}
			if (br->holeCapable) {
				++waterDepth;
				if (water == nullptr || ranksBefore(*br, *water)) {
					water = br;
				}
			} else if (solid == nullptr || ranksBefore(*br, *solid)) {
				solid = br;
			}
		}
		const bool		   solidTagged	= solid != nullptr;
		const std::int64_t solidBlocker = solidTagged ? solid->provenance : kNoBlocker;
		const std::int64_t solidOpening = solidTagged ? solid->opening : kNoOpening;
		const std::int64_t waterBlocker = water != nullptr ? water->provenance : kNoBlocker;
		const std::int64_t waterOpening = water != nullptr ? water->opening : kNoOpening;

		if (solidTagged) {
			return {solidBlocker, solidOpening};
		}
		if (waterDepth % 2 == 1) {
			return {waterBlocker, waterOpening};
		}
		return {};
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
	// point an exact test could read differently (boundsContainSample decides only points
	// on an outline) lies in one.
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
		std::vector<InputSegment> segments;
		ringsArrangementInput(rings, ringEdgeTag, segments);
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
			nt.edgeProvenance = {kNoProvenance, kNoProvenance, kNoProvenance};
			nt.edgeOpening	  = {kNoOpening, kNoOpening, kNoOpening};
			nt.faceBlocker	  = face.blocker;
			nt.faceOpening	  = face.opening;
			result.triangles.push_back(nt);
		}

		// 6. Adjacency and edge provenance, straight from the CDT. A neighbor in a
		// discarded face becomes a mesh boundary. Floor and wall faces share their band
		// edges and so stay linked -- that link is what lets a belief query traverse INTO
		// an unseen wall. Truth/belief gating then happens in the path query, not the
		// topology: the mesh is one connected graph, the filter decides which edges to
		// cross. A constrained edge carries the lowest provenanceId of the rings on it (a
		// single id per nav input ring; nav rings rarely overlap coincidentally the way
		// wall centerlines can).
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
				if (tri.constraint[e] >= 0) {
					const std::vector<std::int64_t>& tags = arrangement.edges[static_cast<std::size_t>(tri.constraint[e])].provenance;
					for (std::size_t i = 0; i < tags.size(); ++i) {
						const std::int64_t id = rings[static_cast<std::size_t>(tagRing(tags[i]))]->provenanceId;
						nt.edgeProvenance[e]  = i == 0 ? id : std::min(nt.edgeProvenance[e], id);
					}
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
			for (std::int32_t ti = 0; ti < static_cast<std::int32_t>(result.triangles.size()); ++ti) {
				NavTriangle& tri = result.triangles[static_cast<std::size_t>(ti)];
				for (int apex = 0; apex < 3; ++apex) {
					storeCorridorWidths(tri, apex, corridorWidthMm(view, search, ti, apex, kUnconstrainedWidth));
				}
			}
		}

		// 9. Uniform-grid spatial index for locateTriangle.
		// Cell size heuristic: target roughly one triangle per cell by setting
		//   cellSize = max(1, floor(sqrt(area / max(1, triangleCount))))
		// where area = AABB area of the whole mesh. This keeps the grid from being
		// either too coarse (many candidates per cell) or so fine it wastes memory.
		// Clamped to [1, 1e9] so the cell count stays sane for any reasonable mesh.
		if (!result.triangles.empty()) {
			// Compute mesh AABB over all vertices.
			Vec2i64 mn = result.vertices[0];
			Vec2i64 mx = result.vertices[0];
			for (const Vec2i64& v : result.vertices) {
				if (v.x < mn.x) mn.x = v.x;
				if (v.y < mn.y) mn.y = v.y;
				if (v.x > mx.x) mx.x = v.x;
				if (v.y > mx.y) mx.y = v.y;
			}

			const std::int64_t spanX = mx.x - mn.x;
			const std::int64_t spanY = mx.y - mn.y;
			// Area as double; exact int would overflow for large mm coordinates.
			const double area = static_cast<double>(spanX) * static_cast<double>(spanY);
			const double n	  = static_cast<double>(result.triangles.size());
			// cellSize >= 1 (integer mm), <= 1e9 (avoids grid of 1 cell being enormous).
			const std::int64_t cellSize = static_cast<std::int64_t>(
				std::max(1.0, std::min(1.0e9, std::floor(std::sqrt(area / std::max(1.0, n))))));

			const std::int32_t cols = static_cast<std::int32_t>((spanX + cellSize - 1) / cellSize) + 1;
			const std::int32_t rows = static_cast<std::int32_t>((spanY + cellSize - 1) / cellSize) + 1;

			// For each cell collect overlapping triangle indices, then sort ascending
			// (so within a cell the linear-scan tie-break is reproduced: lowest index wins).
			const std::int64_t ncells = static_cast<std::int64_t>(cols) * rows;
			std::vector<std::vector<std::int32_t>> perCell(static_cast<std::size_t>(ncells));

			for (std::int32_t ti = 0; ti < static_cast<std::int32_t>(result.triangles.size()); ++ti) {
				const NavTriangle& tri = result.triangles[ti];
				// Triangle AABB in vertex-space.
				std::int64_t txMin = result.vertices[tri.v[0]].x;
				std::int64_t txMax = txMin;
				std::int64_t tyMin = result.vertices[tri.v[0]].y;
				std::int64_t tyMax = tyMin;
				for (int k = 1; k < 3; ++k) {
					const Vec2i64& vk = result.vertices[tri.v[k]];
					if (vk.x < txMin) txMin = vk.x;
					if (vk.x > txMax) txMax = vk.x;
					if (vk.y < tyMin) tyMin = vk.y;
					if (vk.y > tyMax) tyMax = vk.y;
				}
				// Map to cell range (clamp to grid bounds).
				const std::int32_t c0 = static_cast<std::int32_t>((txMin - mn.x) / cellSize);
				const std::int32_t c1 = static_cast<std::int32_t>((txMax - mn.x) / cellSize);
				const std::int32_t r0 = static_cast<std::int32_t>((tyMin - mn.y) / cellSize);
				const std::int32_t r1 = static_cast<std::int32_t>((tyMax - mn.y) / cellSize);
				for (std::int32_t r = r0; r <= r1 && r < rows; ++r) {
					for (std::int32_t c = c0; c <= c1 && c < cols; ++c) {
						perCell[static_cast<std::size_t>(r * cols + c)].push_back(ti);
					}
				}
			}

			// Sort each cell's candidates ascending and build CSR.
			NavGrid& g = result.grid;
			g.minPt	   = mn;
			g.maxPt	   = mx;
			g.cellSize = cellSize;
			g.cols	   = cols;
			g.rows	   = rows;
			g.cellStart.resize(static_cast<std::size_t>(ncells) + 1);
			g.cellStart[0] = 0;
			for (std::int64_t ci = 0; ci < ncells; ++ci) {
				std::vector<std::int32_t>& cell = perCell[static_cast<std::size_t>(ci)];
				std::sort(cell.begin(), cell.end());
				g.cellStart[static_cast<std::size_t>(ci) + 1] =
					g.cellStart[static_cast<std::size_t>(ci)] + static_cast<std::int32_t>(cell.size());
				g.candidates.insert(g.candidates.end(), cell.begin(), cell.end());
			}
		}

		return result;
	}

} // namespace geometry::nav
