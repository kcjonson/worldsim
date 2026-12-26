#pragma once

#include "../core/IncrementalHashMap.h"
#include "CorridorWidth.h"
#include "MeshComponents.h"
#include "NavMesh.h"
#include "PathQuery.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <queue>
#include <span>
#include <utility>
#include <vector>

// The path search behind PathQuery.h, written once for the round planet (globe/PathQuery.cpp) and
// for the plane tests compare it with (FlatNavMesh.cpp). Internal to geometry: only those two
// include it, and each instantiates PathSearch for its view.
//
// What differs between the two is a PathSurface, one specialization per view:
//   Point               a mesh corner, a path's end, or a bend, as the caller has it
//   Spot                a point as the string-pull reads it: a Point, one pulled in from a corner,
//                       or a mix of two (+, -, and * a number are straight mixes)
//   PathSurface(view, start), reading(view), local(point), global(point), locate(view, point)
//                       what a search from `start` reads relative to
//   costCap(maxCost), capsReach()
//                       the longest walk worth trying, and whether a goal straight past it is
//                       dropped unsearched
//   spot(point), rounded(spot), same(a, b), distance(a, b)
//   turn(a, b, c)       above zero when c is left of the line from a to b, zero on it. What the
//                       string-pull bends by.
//   lean(a, b, c)       the same to within rounding, and linear in c. Only bounds read it.
//   along(from, to, length, offset)
//                       the spot `offset` of the way from one end of an edge `length` long
//   shortestCrossing(a, b, from, target)
//                       the spot of [a, b] where the walk from -> spot -> target is shortest
//   pastSight(apex, a, b, target)
//                       too far apart for a bound through [a, b]; the straight distance is the bound
//   onLine(a, b, point), tieKey(corners, entry, apex)
//   runsOn(a, b, point) whether the walk a -> b -> point goes straight on at b, which then says nothing
//   kDoorCornersAreFree whether a door's outline can have a corner out in the open, clear of the walls
//   kFreeCornerSlackMm  how much less than a disc's radius clear such a corner may be

namespace geometry::nav::search {

	template <typename View> struct PathSurface;

	// Locate which edge of `from` faces neighbor `to`.
	inline int sharedEdgeIndex(const NavTriangle& from, std::int32_t to) {
		for (int e = 0; e < 3; ++e) {
			if (from.neighbor[e] == to) {
				return e;
			}
		}
		return -1;
	}

	// The apex (local vertex index) shared by two edges of a triangle: the vertex
	// common to edge e1 = (v[e1],v[e1+1]) and e2 = (v[e2],v[e2+1]). For two distinct
	// edges of a triangle exactly one vertex is shared; that vertex keys the Demyen
	// edge-pair width for the passage that enters one edge and leaves the other.
	inline int apexVertexOfEdgePair(int e1, int e2) {
		const int a0 = e1, a1 = (e1 + 1) % 3;
		const int b0 = e2, b1 = (e2 + 1) % 3;
		if (a0 == b0 || a0 == b1) {
			return a0;
		}
		return a1; // a1 must be the shared vertex (distinct edges share one vertex)
	}

	// Does triangle `t` admit a disc of diameter `2*radius` passing between the edges
	// meeting at apex `apexLocal`? Demyen edge-pair width vs common-knowledge
	// obstacles. kUnconstrainedWidth always admits. Exact: width is the floored mm
	// clearance, and floor(width) >= 2r iff width >= 2r for the integer threshold.
	inline bool widthAdmits(const NavTriangle& t, int apexLocal, std::int64_t diameterMm) {
		return t.edgePairWidthMm[apexLocal] >= diameterMm;
	}

	// A belief's questions, asked of either form: the caller's sets (standingTriangle)
	// or a search's own sorted copies.
	inline bool knowsAll(const BeliefFilter& belief) {
		return belief.knownSegments == nullptr;
	}
	inline bool knowsSegment(const BeliefFilter& belief, std::uint64_t segment) {
		return belief.knownSegments->count(segment) != 0;
	}
	inline bool knowsOpening(const BeliefFilter& belief, std::uint64_t opening) {
		return belief.knownOpenings != nullptr && belief.knownOpenings->count(opening) != 0;
	}
	inline bool knowsAll(const SearchBelief& belief) {
		return belief.truth;
	}
	inline bool knowsSegment(const SearchBelief& belief, std::uint64_t segment) {
		return std::binary_search(belief.knownSegments.begin(), belief.knownSegments.end(), segment);
	}
	inline bool knowsOpening(const SearchBelief& belief, std::uint64_t opening) {
		return std::binary_search(belief.knownOpenings.begin(), belief.knownOpenings.end(), opening);
	}

	// Whether a belief has seen wall `blocker` (> 0): a blocker's id, or a blocker group's
	// tag, seen when any blocker in the group is. A group tag the mesh has no list for is
	// seen, so a lost list never opens a way.
	template <typename View, typename Belief>
	inline bool knowsBlocker(const View& mesh, std::int64_t blocker, const Belief& belief) {
		if (knowsAll(belief)) {
			return true;
		}
		if (isBlockerGroupTag(blocker)) {
			const std::vector<std::int64_t>* group = mesh.blockerGroup(blocker);
			assert(group != nullptr);
			return group == nullptr || std::any_of(group->begin(), group->end(), [&belief](std::int64_t member) {
					   return knowsSegment(belief, static_cast<std::uint64_t>(member));
				   });
		}
		return knowsSegment(belief, static_cast<std::uint64_t>(blocker));
	}

	// Is triangle `t` crossable for this belief? The truth-vs-belief predicate from
	// pathfinding-architecture section 5; the door-span trick (a pathable door's
	// footprint is a blocked face carrying faceOpening) is what makes a truth query
	// reproduce v1: solid wall blocks, door passes.
	template <typename View, typename Belief>
	inline bool traversable(const View& mesh, std::int32_t tri, const Belief& belief) {
		const NavTriangle& t = mesh.triangle(tri);
		if (isFloorFace(t)) {
			return true; // real floor
		}
		if (isCommonKnowledgeTerrainFace(t)) {
			return false; // common-knowledge terrain: always blocks, filter or not
		}
		// faceBlocker > 0: a blocker's id, or a blocker group's tag.
		if (knowsAll(belief)) {
			// TRUTH: the blocker is solid unless this face is a door span.
			return t.faceOpening != kNoOpening;
		}
		// BELIEF: an unseen blocker is absent (walkable); a seen one blocks unless the
		// agent also knows a door through it on this very face.
		if (!knowsBlocker(mesh, t.faceBlocker, belief)) {
			return true;
		}
		return t.faceOpening != kNoOpening && knowsOpening(belief, static_cast<std::uint64_t>(t.faceOpening));
	}

	// The triangle a walker stands in at p, located as `tri`: tri itself when this
	// belief crosses it, else, for a p on an edge or corner of tri, the triangle holding
	// p it crosses whose sorted corners come first, then tri. Point location settles a
	// shared edge or corner by geometry alone, so a start on an obstacle's or wall's edge
	// would otherwise land in the blocked face and find no path. `touch` is told every
	// triangle read.
	template <typename View, typename Belief, typename Touch>
	std::int32_t standOn(const View& mesh, std::int32_t tri, const typename View::Point& p, const Belief& belief, Touch&& touch) {
		if (tri >= 0) {
			touch(tri);
		}
		if (tri < 0 || traversable(mesh, tri, belief)) {
			return tri;
		}
		using Corners = std::array<typename View::Point, 3>;
		std::int32_t		   best = -1;
		std::optional<Corners> bestCorners;
		auto				   consider = [&](std::int32_t u) {
			  if (u < 0) {
				  return;
			  }
			  touch(u);
			  if (!traversable(mesh, u, belief)) {
				  return;
			  }
			  const NavTriangle& t = mesh.triangle(u);
			  Corners			 corners{mesh.vertex(t.v[0]), mesh.vertex(t.v[1]), mesh.vertex(t.v[2])};
			  std::sort(corners.begin(), corners.end());
			  if (best < 0 || corners < *bestCorners) {
				  best		  = u;
				  bestCorners = corners;
			  }
		};
		const NavTriangle& t = mesh.triangle(tri);
		for (int e = 0; e < 3; ++e) {
			const auto a = mesh.vertex(t.v[e]);
			const auto b = mesh.vertex(t.v[(e + 1) % 3]);
			if (p == a) {
				// A corner: every triangle round it holds p.
				std::int32_t cur = tri;
				int			 li	 = e;
				for (;;) {
					consider(cur);
					const std::int32_t nb = mesh.triangle(cur).neighbor[(li + 2) % 3];
					if (nb < 0 || nb == tri) {
						break;
					}
					touch(nb);
					const NavTriangle& next = mesh.triangle(nb);
					li						= next.v[0] == t.v[e] ? 0 : (next.v[1] == t.v[e] ? 1 : 2);
					cur						= nb;
				}
				cur = tri;
				li	= e;
				for (;;) {
					const std::int32_t nb = mesh.triangle(cur).neighbor[li];
					if (nb < 0 || nb == tri) {
						break;
					}
					touch(nb);
					const NavTriangle& next = mesh.triangle(nb);
					li						= next.v[0] == t.v[e] ? 0 : (next.v[1] == t.v[e] ? 1 : 2);
					cur						= nb;
					consider(cur);
				}
			} else if (PathSurface<View>::onLine(a, b, p)) {
				consider(t.neighbor[e]);
			}
		}
		return best >= 0 ? best : tri;
	}

	[[nodiscard]] inline std::int64_t discDiameterMm(std::int64_t agentRadiusMm) {
		return (agentRadiusMm > 0) ? agentRadiusMm * 2 : 0;
	}

	// Collapse consecutive duplicate points and points the walk goes straight on at.
	template <typename Surface>
	void appendTaut(std::vector<typename Surface::Point>& out, const typename Surface::Point& p) {
		if (!out.empty() && out.back() == p) {
			return;
		}
		if (out.size() >= 2 && Surface::runsOn(out[out.size() - 2], out.back(), p)) {
			out.back() = p;
			return;
		}
		out.push_back(p);
	}

	// Does a disc need to keep its radius from corner i of triangle t? Only if some
	// triangle around that vertex is one this query cannot cross, or the vertex is on the
	// mesh boundary. A vertex in open ground (a seam's split vertex, a free diagonal's
	// end) is no obstacle, and pulling a portal in from it would bend paths at nothing.
	template <typename View>
	bool isCorner(const View& mesh, std::int32_t t, int i, const SearchBelief& belief) {
		std::int32_t cur = t;
		int			 li	 = i;
		for (;;) {
			if (!traversable(mesh, cur, belief)) {
				return true;
			}
			const NavTriangle&	tri = mesh.triangle(cur);
			const std::uint32_t v	= tri.v[li];
			const std::int32_t	nb = tri.neighbor[(li + 2) % 3]; // across the edge ending at v
			if (nb < 0) {
				return true;
			}
			if (nb == t) {
				return false;
			}
			const NavTriangle& next = mesh.triangle(nb);
			li						= next.v[0] == v ? 0 : (next.v[1] == v ? 1 : 2);
			cur						= nb;
		}
	}

	// Edge e of triangle t as a portal, in the string-pull's terms: the edge runs
	// v[e] -> v[e+1] with t's interior on its left, so walking out through it the
	// tail is `left` and the head `right` under the funnel's sign convention. An end
	// a disc must keep clear of is pulled in along the edge (see portalSpan), so the
	// taut path keeps that clearance from the walls.
	//
	// CLEARANCE CAVEAT: this per-endpoint inset along the portal edge approximates
	// the true radius-offset (Minkowski) shortest path. When a leg rounds an obstacle
	// vertex at an oblique angle, the emitted polyline can under-clear that vertex by
	// a few percent of the radius. The routing DECISION is sound (the width gates
	// never route a disc through a gap narrower than its diameter); only the emitted
	// geometry is approximate near oblique corners.
	template <typename Spot> struct PortalSpan {
		Spot left;
		Spot right;
	};

	// What a vertex's star holds, for isCorner: nothing a walker can be stopped by
	// (open ground, never a corner), common-knowledge terrain (a corner for every
	// query), the mesh boundary (a corner for every query), or walls and doors (a
	// corner or not by belief, so walked per query).
	enum class Star : std::uint8_t { Unknown, Open, Boundary, Obstacle, Walls };

	template <typename View>
	Star starOf(const View& mesh, std::int32_t t, int i) {
		std::int32_t cur	 = t;
		int			 li		 = i;
		bool		 walls	 = false;
		bool		 terrain = false;
		for (;;) {
			const NavTriangle& tri = mesh.triangle(cur);
			terrain				   = terrain || isCommonKnowledgeTerrainFace(tri);
			walls				   = walls || (!isFloorFace(tri) && !isCommonKnowledgeTerrainFace(tri));
			const std::uint32_t v  = tri.v[li];
			const std::int32_t	nb = tri.neighbor[(li + 2) % 3]; // across the edge ending at v
			if (nb < 0) {
				return Star::Boundary;
			}
			if (nb == t) {
				return walls ? Star::Walls : (terrain ? Star::Obstacle : Star::Open);
			}
			const NavTriangle& next = mesh.triangle(nb);
			li						= next.v[0] == v ? 0 : (next.v[1] == v ? 1 : 2);
			cur						= nb;
		}
	}

	struct IdHash {
		std::uint64_t operator()(std::uint64_t id) const {
			id ^= id >> 31;
			id *= 0xBF58476D1CE4E5B9ULL;
			return id ^ (id >> 29);
		}
	};

	// Each vertex's Star, walked once per search and held by the search, so it costs
	// what the search asks about and goes with it. No belief enters it: the goal-side
	// phase and the search from the start share one.
	struct StarMemo {
		IncrementalHashMap<std::uint32_t, Star, IdHash> star; // by vertex

		// Calls `reads` when the star is walked: the search hasn't asked about this vertex.
		template <typename View, typename Reads>
		Star starAt(const View& mesh, std::int32_t t, int i, Reads&& reads) {
			const std::uint32_t v = mesh.triangle(t).v[i];
			if (const Star* known = star.find(v)) {
				return *known;
			}
			reads();
			const Star s = starOf(mesh, t, i);
			star.insert(v, s);
			return s;
		}
	};

	// Whether a vertex is a corner for one search: from its star alone, except round
	// walls (a corner or not by the belief); those are walked once and kept here.
	struct CornerAnswers {
		IncrementalHashMap<std::uint32_t, std::uint8_t, IdHash> known; // by vertex: 1 a corner, 0 not

		template <typename View, typename Reads>
		bool at(const View& mesh, StarMemo& stars, std::int32_t t, int i, const SearchBelief& belief, Reads&& reads) {
			const Star s = stars.starAt(mesh, t, i, std::forward<Reads>(reads));
			if (s != Star::Walls) {
				return s != Star::Open;
			}
			const std::uint32_t v = mesh.triangle(t).v[i];
			if (const std::uint8_t* corner = known.find(v)) {
				return *corner != 0;
			}
			const bool corner = isCorner(mesh, t, i, belief);
			known.insert(v, corner ? 1 : 0);
			return corner;
		}
	};

	// Triangle ids a search has read, each once, in the order first read.
	struct Touched {
		IncrementalHashMap<std::int32_t, std::uint8_t, IdHash> seen;
		std::vector<std::int32_t>							   ids;

		void add(std::int32_t triangle) {
			if (seen.find(triangle) == nullptr) {
				seen.insert(triangle, 1);
				ids.push_back(triangle);
			}
		}
		bool has(std::int32_t triangle) const { return seen.find(triangle) != nullptr; }
	};

	// The corridor width against what one search's belief blocks: the stored widths'
	// common-knowledge obstacles and the mesh edge, and the walls the belief holds. From a
	// triangle that is not itself a wall face, the stored all-walls width is never wider than
	// the belief's:
	//  - A pair it admits fits under any belief, and a belief that holds no wall has the stored
	//    width as its own: both admit with nothing read.
	//  - A belief that holds the blocker the all-walls width was measured to, on a face no door
	//    spans, has that width exactly, so only the free apex below can admit past it. Where
	//    the stored wall at the apex is held too, the refusal stands unread; at a mixed apex
	//    (several walls, or a door span) the faces round it are asked, and with no wall there
	//    the belief walks on, the refusal stands without a width search. The truth holds every
	//    blocker.
	// From a wall face the belief crosses, the all-walls width is measured from inside the
	// wall and bounds nothing, so the pair is measured.
	//  - At the corner of a wall the belief does not hold, the pair admits when the corner is
	//    at least the radius, less kFreeCornerSlackMm, from every obstacle edge the belief holds
	//    (a free apex).
	//  - Else a width search against the belief, capped at the disc's diameter so it reads
	//    only triangles within one diameter of the apex.
	// Every triangle asked about is touched, so a patch there restarts the search. A
	// triangle's first ask tests the belief and is a read; its answer is kept for the search,
	// and a later ask is a lookup (kWorkPerClearanceRead, kWorkPerClearanceLookup). A pair's
	// answer is kept too, and asking it again is a lookup.
	struct BeliefClearance {
		IncrementalHashMap<std::int32_t, std::uint8_t, IdHash>	answers; // by triangle: 1 open, 2 blocked
		IncrementalHashMap<std::int64_t, std::uint8_t, IdHash>	pairs;	 // by 3 * triangle + apex: 1 admitted, 2 refused
		IncrementalHashMap<std::int32_t, std::uint32_t, IdHash> visits;	 // by triangle: the walk that last entered it
		std::vector<std::int32_t>								queue;	 // the free-apex walk's triangles
		std::uint32_t											visitStamp = 0;
		std::int64_t											searches   = 0;
		std::int64_t											reads	   = 0;
		std::int64_t											lookups	   = 0;

		// Work units the gate has done.
		std::int64_t work() const { return reads * kWorkPerClearanceRead + lookups * kWorkPerClearanceLookup; }

		static bool holdsWalls(const SearchBelief& belief) { return belief.truth || !belief.knownSegments.empty(); }

		template <typename View>
		bool admits(
			const View&			mesh,
			std::int32_t		tri,
			int					apex,
			std::int64_t		diameterMm,
			std::int64_t		radiusMm,
			const SearchBelief& belief,
			Touched&			touched
		) {
			const NavTriangle& face = mesh.triangle(tri);
			const auto		   i = static_cast<std::size_t>(apex);
			const bool		   inWall = face.faceBlocker > 0;
			if (diameterMm <= 0 || !holdsWalls(belief) || (!inWall && face.edgePairWallWidthMm[i] >= diameterMm)) {
				return true;
			}
			const std::int64_t pair = 3 * static_cast<std::int64_t>(tri) + apex;
			if (const std::uint8_t* known = pairs.find(pair)) {
				++lookups;
				return *known == 1;
			}
			const bool setByDoor = (face.wallWidthBlockerIsDoor & (1U << static_cast<unsigned>(apex))) != 0;
			const bool boundHolds = !inWall && !setByDoor && holdsBlocker(mesh, face.edgePairWallWidthBlocker[i], belief);
			if (boundHolds && holdsApexWall(mesh, face.apexWallBlocker[i], belief)) {
				pairs.insert(pair, 2);
				return false;
			}
			const bool admitted = measure(mesh, tri, apex, diameterMm, radiusMm, boundHolds, belief, touched);
			pairs.insert(pair, admitted ? 1 : 2);
			return admitted;
		}

	  private:
		// Whether the wall at an apex (NavTriangle::apexWallBlocker) blocks for this belief,
		// so the apex is no free corner: true with no wall there, false when walls meet there.
		template <typename View>
		static bool holdsApexWall(const View& mesh, std::int64_t apexWall, const SearchBelief& belief) {
			if (apexWall == kNoBlocker || (belief.truth && !(PathSurface<View>::kDoorCornersAreFree && apexWall == kMixedWallsBlocker))) {
				return true;
			}
			return apexWall != kMixedWallsBlocker && knowsBlocker(mesh, apexWall, belief);
		}

		// Whether a face carrying `blocker` blocks for this belief wherever no door spans it:
		// common-knowledge terrain and the mesh edge always, a wall or a blocker group when
		// the belief holds it.
		template <typename View>
		static bool holdsBlocker(const View& mesh, std::int64_t blocker, const SearchBelief& belief) {
			if (blocker == kNoBlocker) {
				return false;
			}
			return blocker < 0 || knowsBlocker(mesh, blocker, belief);
		}

		// `boundHolds`: the belief holds the blocker that set the stored all-walls width, on a
		// face no door spans, from a triangle that is no wall face, so its width is that one.
		template <typename View>
		bool measure(
			const View&			mesh,
			std::int32_t		tri,
			int					apex,
			std::int64_t		diameterMm,
			std::int64_t		radiusMm,
			bool				boundHolds,
			const SearchBelief& belief,
			Touched&			touched
		) {
			auto blocked = [&](std::int32_t triangle) {
				if (const std::uint8_t* known = answers.find(triangle)) {
					++lookups;
					return *known == 2;
				}
				++reads;
				touched.add(triangle);
				const bool shut = !traversable(mesh, triangle, belief);
				answers.insert(triangle, shut ? 2 : 1);
				return shut;
			};
			auto firstVisit = [&](std::int32_t triangle) {
				if (std::uint32_t* stamp = visits.find(triangle)) {
					const bool fresh = *stamp != visitStamp;
					*stamp			 = visitStamp;
					return fresh;
				}
				visits.insert(triangle, visitStamp);
				return true;
			};
			const std::uint32_t corner = mesh.triangle(tri).v[static_cast<std::size_t>(apex)];
			if (!belief.truth || PathSurface<View>::kDoorCornersAreFree) {
				// A wall face the belief crosses: a wall it does not hold, or a door. Every fan
				// triangle is asked, and so touched.
				auto unheldWall = [&](std::int32_t triangle) {
					return !blocked(triangle) && mesh.triangle(triangle).faceBlocker > 0;
				};
				if (corridor::anyAroundVertex(mesh, tri, corner, unheldWall)) {
					restamp();
					if (corridor::clearOfObstacles(mesh, blocked, firstVisit, tri, corner, radiusMm - PathSurface<View>::kFreeCornerSlackMm, queue)) {
						return true;
					}
				}
			}
			// Where the free-apex rule has not admitted the pair, a held setter's width is the
			// belief's: refuse unmeasured.
			if (boundHolds) {
				return false;
			}
			++searches;
			restamp();
			return corridor::widthAt(mesh, blocked, firstVisit, tri, apex, diameterMm).mm >= diameterMm;
		}

		void restamp() {
			if (++visitStamp == 0) {
				visits.clear();
				visitStamp = 1;
			}
		}
	};

	// Edge e of triangle t as a portal, each end a disc must keep clear of pulled in
	// along the edge by the radius. With both ends pulled in, each moves at most half the
	// edge (the width gates have judged that the disc fits); with one, it may move the
	// whole edge, so a short edge from a corner still keeps the disc its radius away.
	// cornerAt(i) says whether corner i of t is one.
	template <typename Surface, typename View, typename CornerAt>
	inline PortalSpan<typename Surface::Spot>
	portalSpan(const Surface& surface, const View& mesh, std::int32_t t, int e, double radius, CornerAt&& cornerAt) {
		using Spot = typename Surface::Spot;
		const NavTriangle& tri = mesh.triangle(t);
		PortalSpan<Spot>   span{surface.spot(mesh.vertex(tri.v[e])), surface.spot(mesh.vertex(tri.v[(e + 1) % 3]))};
		if (radius <= 0.0) {
			return span;
		}
		const bool leftEnd	= cornerAt(e);
		const bool rightEnd = cornerAt((e + 1) % 3);
		const Spot tail		= span.left;
		if (leftEnd) {
			span.left = surface.pulledIn(tail, span.right, radius, rightEnd);
		}
		if (rightEnd) {
			span.right = surface.pulledIn(span.right, tail, radius, leftEnd);
		}
		return span;
	}

	// A portal as the string-pull reads it, with the search label that enters
	// through it (-1 where none does: the final string-pull).
	template <typename Spot> struct Portal {
		Spot		 left;
		Spot		 right;
		std::int32_t label = -1;
	};

	// A corridor's funnel: the last corner its taut path bends at (apex), the path
	// length to it, and the cone of directions from the apex that pass every portal
	// since, bounded by `left` and `right`. A bound equal to the apex is open. Each
	// point records the label whose portal it came from, so a bend can look back.
	template <typename Spot> struct Funnel {
		Spot		 apex;
		Spot		 left;
		Spot		 right;
		double		 length	   = 0.0;
		std::int32_t apexFrom  = -1;
		std::int32_t leftFrom  = -1;
		std::int32_t rightFrom = -1;
	};

	template <typename Spot>
	inline Funnel<Spot> funnelAt(const Spot& p, std::int32_t state) {
		return {p, p, p, 0.0, state, state, state};
	}

	// One portal into a funnel that needs no bend for it: narrow the bounds and say so,
	// or leave the funnel as it was and say a bend is due.
	template <typename Surface, typename Spot>
	inline bool narrow(const Surface& surface, Funnel<Spot>& f, const Portal<Spot>& p) {
		const bool rightTightens = surface.turn(f.apex, f.right, p.right) <= 0.0;
		if (rightTightens && !surface.same(f.apex, f.right) && surface.turn(f.apex, f.left, p.right) <= 0.0) {
			return false;
		}
		const bool leftTightens = surface.turn(f.apex, f.left, p.left) >= 0.0;
		const Spot right	   = rightTightens ? p.right : f.right;
		if (leftTightens && !surface.same(f.apex, f.left) && surface.turn(f.apex, right, p.left) >= 0.0) {
			return false;
		}
		if (rightTightens) {
			f.right		= p.right;
			f.rightFrom = p.label;
		}
		if (leftTightens) {
			f.left	   = p.left;
			f.leftFrom = p.label;
		}
		return true;
	}

	// Mononen's "simple stupid funnel" string-pull of `portals` into `f`: each
	// portal narrows the cone, and one wholly past a bound bends the path at that
	// bound, which becomes the apex; the pull then resumes from the portal after the
	// one that bound came from. A bound from before `portals` resumes at the start,
	// so the cone after it is only as narrow as the portals given; the result says
	// whether that happened. `bends` (when given) collects the bend points.
	template <typename Surface, typename Spot>
	inline bool pull(const Surface& surface, Funnel<Spot>& f, const std::vector<Portal<Spot>>& portals, std::vector<typename Surface::Point>* bends) {
		bool		 lostHistory = false;
		std::int64_t leftIdx	 = -1;
		std::int64_t rightIdx	 = -1;
		auto		 bendAt		 = [&](const Spot& p, std::int32_t from, std::int64_t idx) {
			if (bends != nullptr) {
				appendTaut<Surface>(*bends, surface.rounded(p));
			}
			f.length += surface.distance(f.apex, p);
			f.apex		= p;
			f.apexFrom	= from;
			f.left		= p;
			f.right		= p;
			f.leftFrom	= from;
			f.rightFrom = from;
			leftIdx		= idx;
			rightIdx	= idx;
			lostHistory = lostHistory || idx < 0;
			return idx + 1;
		};
		for (std::int64_t i = 0; i < static_cast<std::int64_t>(portals.size()); ++i) {
			const Portal<Spot>& p = portals[static_cast<std::size_t>(i)];
			// Tighten the right bound.
			if (surface.turn(f.apex, f.right, p.right) <= 0.0) {
				if (surface.same(f.apex, f.right) || surface.turn(f.apex, f.left, p.right) > 0.0) {
					f.right		= p.right;
					f.rightFrom = p.label;
					rightIdx	= i;
				} else {
					// Right crosses left: the left bound becomes the apex.
					i = bendAt(f.left, f.leftFrom, leftIdx) - 1;
					continue;
				}
			}
			// Tighten the left bound.
			if (surface.turn(f.apex, f.left, p.left) >= 0.0) {
				if (surface.same(f.apex, f.left) || surface.turn(f.apex, f.right, p.left) < 0.0) {
					f.left	   = p.left;
					f.leftFrom = p.label;
					leftIdx	   = i;
				} else {
					// Left crosses right: the right bound becomes the apex.
					i = bendAt(f.right, f.rightFrom, rightIdx) - 1;
					continue;
				}
			}
		}
		return lostHistory;
	}

	// A lower bound on the walk from the corridor's start to `target` that leaves the
	// corridor through `portal` (the portal the funnel was last pulled through). Every
	// such walk reaches the apex and crosses the portal: straight to the part the cone
	// sees, or round a bound to the part past it. So the least of those three, each to
	// its best crossing and then straight on, is no longer than any of them.
	template <typename Surface, typename Spot>
	inline double walkVia(const Surface& surface, const Funnel<Spot>& f, const Portal<Spot>& portal, const Spot& target) {
		if (surface.pastSight(f.apex, portal.left, portal.right, target)) {
			return f.length + surface.distance(f.apex, target);
		}
		// The common case first: the straight line from the apex to the target crosses
		// the portal where the cone sees it, and nothing is shorter than that line.
		const double sideApex	= surface.lean(portal.left, portal.right, f.apex);
		const double sideTarget = surface.lean(portal.left, portal.right, target);
		if ((sideApex > 0.0 && sideTarget < 0.0) || (sideApex < 0.0 && sideTarget > 0.0)) {
			const Spot x = f.apex + (target - f.apex) * (sideApex / (sideApex - sideTarget));
			if (surface.lean(f.apex, target, portal.left) * surface.lean(f.apex, target, portal.right) <= 0.0 &&
				(surface.same(f.left, f.apex) || surface.lean(f.apex, f.left, x) >= 0.0) && (surface.same(f.right, f.apex) || surface.lean(f.apex, f.right, x) <= 0.0)) {
				return f.length + surface.distance(f.apex, target);
			}
		}
		const Spot	d  = portal.right - portal.left;
		double		lo = 0.0;
		double		hi = 1.0;
		// Keep the points of the portal on the inner side of a bound: lean against the
		// bound's ray is linear along the portal.
		auto clip = [&](const Spot& bound, double side) {
			if (surface.same(bound, f.apex)) {
				return;
			}
			const double a0 = side * surface.lean(f.apex, bound, portal.left);
			const double a1 = side * surface.lean(f.apex, bound, portal.right);
			if (a0 >= 0.0 && a1 >= 0.0) {
				return;
			}
			if (a0 < 0.0 && a1 < 0.0) {
				lo = 1.0;
				hi = 0.0;
				return;
			}
			const double t = a0 / (a0 - a1);
			if (a0 < 0.0) {
				lo = std::max(lo, t);
			} else {
				hi = std::min(hi, t);
			}
		};
		clip(f.left, 1.0);
		clip(f.right, -1.0);
		if (lo > hi) {
			// Rounding left the cone just off the portal: the whole portal still bounds it.
			lo = 0.0;
			hi = 1.0;
		}
		auto via = [&](const Spot& from, double t0, double t1) {
			const Spot x = surface.shortestCrossing(portal.left + d * t0, portal.left + d * t1, from, target);
			return surface.distance(from, x) + surface.distance(x, target);
		};
		double best = via(f.apex, lo, hi);
		if (lo > 0.0) {
			best = std::min(best, surface.distance(f.apex, f.left) + via(f.left, 0.0, lo));
		}
		if (hi < 1.0) {
			best = std::min(best, surface.distance(f.apex, f.right) + via(f.right, hi, 1.0));
		}
		return f.length + best;
	}

	// The corridor's taut length to p once p is pulled in as its last portal.
	template <typename Surface, typename Spot>
	inline double lengthTo(const Surface& surface, const Funnel<Spot>& f, const Spot& p) {
		return f.length + surface.distance(f.apex, p);
	}

	// A search label: one corridor's funnel reaching a state (triangle, entry edge),
	// with the portal it entered by and the label it came from.
	template <typename Spot> struct Label {
		Funnel<Spot> funnel;
		Portal<Spot> entry;
		double		 best	  = 0.0;
		std::int32_t state	  = -1;
		std::int32_t cameFrom = -1;
		bool		 closed	  = false;
		bool		 exact	  = false; // best is the corridor's taut length to goal `goal`
		std::int32_t goal	  = -1;
		// Its funnel's lengths to its entry (reachOf), once another corridor has come to its state.
		std::array<double, 3> reach{};
		bool				  reachKnown = false;
	};

	// Labels by id, in pages that never move. A search makes thousands, and a page is small enough for the heap to hand on
	// from one search to the next.
	template <typename Spot> class LabelPages {
	  public:
		std::size_t		   size() const { return count; }
		Label<Spot>&	   operator[](std::size_t id) { return pages[id / kPageSize][id % kPageSize]; }
		const Label<Spot>& operator[](std::size_t id) const { return pages[id / kPageSize][id % kPageSize]; }

		void push_back(const Label<Spot>& label) {
			if (count == pages.size() * kPageSize) {
				pages.push_back(std::make_unique_for_overwrite<Label<Spot>[]>(kPageSize));
			}
			(*this)[count++] = label;
		}

	  private:
		static constexpr std::size_t kPageSize = 64;

		std::vector<std::unique_ptr<Label<Spot>[]>> pages;
		std::size_t									count = 0;
	};

	// A state holds up to kLabelsPerState corridors at once. Corridors that bend at
	// different corners can each be the better one depending on the portals still
	// to come, so one is dropped only when another is at least as short to every
	// point of the shared portal (its ends and middle), or, with the state full,
	// when it scores worst.
	constexpr int kLabelsPerState = 2;

	struct StateLabels {
		std::array<std::int32_t, kLabelsPerState> ids{};
		int										  count = 0;
	};

	// A funnel's lengths to the sample points of a portal: its ends and middle.
	// The corridor's taut length to p, a point of the portal it was last pulled
	// through: straight when the cone sees p, else round the bound p lies past.
	template <typename Surface, typename Spot>
	inline double reachTo(const Surface& surface, const Funnel<Spot>& f, const Spot& p) {
		if (!surface.same(f.left, f.apex) && surface.lean(f.apex, f.left, p) < 0.0) {
			return f.length + surface.distance(f.apex, f.left) + surface.distance(f.left, p);
		}
		if (!surface.same(f.right, f.apex) && surface.lean(f.apex, f.right, p) > 0.0) {
			return f.length + surface.distance(f.apex, f.right) + surface.distance(f.right, p);
		}
		return f.length + surface.distance(f.apex, p);
	}

	template <typename Surface, typename Spot>
	inline std::array<double, 3> reachOf(const Surface& surface, const Funnel<Spot>& f, const Portal<Spot>& portal) {
		return {reachTo(surface, f, portal.left), reachTo(surface, f, portal.right), reachTo(surface, f, Spot((portal.left + portal.right) * 0.5))};
	}

	// Is a corridor reaching a portal with lengths `a` at least as short as one with `b`?
	inline bool noLonger(const std::array<double, 3>& a, const std::array<double, 3>& b) {
		return a[0] <= b[0] && a[1] <= b[1] && a[2] <= b[2];
	}

	// Mixes a coordinate into a geometric tie key.
	inline std::uint64_t mixKey(std::uint64_t key, std::uint64_t value) {
		key ^= value + 0x9E3779B97F4A7C15ULL + (key << 6) + (key >> 2);
		key ^= key >> 31;
		key *= 0xBF58476D1CE4E5B9ULL;
		return key ^ (key >> 27);
	}

	// Open-set node: score, then a key mixed from geometry (the triangle's corners,
	// the entry edge's ends, the apex), so equal scores resolve the same way whatever
	// slots the triangles sit in. std::priority_queue is a max-heap, hence the
	// reversed comparisons.
	struct Node {
		double		  f;
		double		  near; // distance on from the entry portal's middle to the nearest goal: nearer first
		std::uint64_t tie;
		std::int32_t  label;
	};
	struct NodeWorse {
		bool operator()(const Node& a, const Node& b) const {
			if (a.f != b.f) {
				return a.f > b.f;
			}
			if (a.near != b.near) {
				return a.near > b.near;
			}
			return a.tie > b.tie;
		}
	};

	// Where one A* runs from and to: points, and the triangles they stand on.
	template <typename Point> struct Ends {
		Point					  start;
		std::int32_t			  startTri = -1;
		std::vector<Point>		  goals;
		std::vector<std::int32_t> goalTris;
	};

	// One A* from a start toward its goals, run a slice at a time (see SearchState).
	//
	// Search state is (triangle, entry-edge): the squeeze the agent must clear to
	// LEAVE a triangle depends on which edge it ENTERED by (Demyen edge-pair width
	// keyed by the apex shared by the entry and exit edges), so the same triangle is
	// distinct per entry edge. entry == 3 is the start triangle (no entry edge, no
	// squeeze). At most 4 states per triangle.
	//
	// A label is one corridor reaching a state, carrying the corridor's funnel (see
	// Funnel), scored by the funnel's length on to the nearest goal: what the corridor's
	// taut path would be if the rest were open ground, and never more than it. A
	// corridor's score depends on where its walls and corners are, not on how its open
	// ground is cut into triangles, so seams and free diagonals do not steer the search.
	// A state keeps up to kLabelsPerState labels (see there). A label popped in a goal's
	// triangle is pulled exactly to that goal and pushed again at that length;
	// the first to pop at its exact length is the corridor the search returns. Where
	// other goals lie in other triangles, the corridor also goes on, and its exact walk
	// waits in the open set as a label of its own.
	//
	// Labels and states live in the sweep, the states in a hash map, so a sweep costs
	// what it touches, not the mesh's size.
	template <typename View> class Sweep {
	  public:
		using Surface = PathSurface<View>;
		using Point	  = typename Surface::Point;
		using Spot	  = typename Surface::Spot;

		Sweep(const Surface& surface, const View& mesh, Ends<Point> endsIn, std::int64_t agentRadiusMm, const SearchBelief& beliefIn, double maxCost,
			  Touched& touchedIn)
			: surface(surface), ends(std::move(endsIn)), belief(beliefIn), touched(touchedIn) {
			diameterMm = discDiameterMm(agentRadiusMm);
			radiusMm   = agentRadiusMm;
			radius	   = static_cast<double>(agentRadiusMm);
			// Scores are bounds on unrounded walks and a cost is the rounded walk's, so the
			// cap takes a millimetre's slack: a walk costing the cap to within rounding is kept.
			costCap = maxCost + 1.0;
			startSpot = surface.spot(ends.start);
			for (const Point& g : ends.goals) {
				goalSpots.push_back(surface.spot(g));
			}
			goalsShareTriangle = std::all_of(ends.goalTris.begin(), ends.goalTris.end(), [&](std::int32_t t) { return t == ends.goalTris.front(); });

			const std::int32_t startState = stateId(ends.startTri, kStartEntry);
			Label<Spot>		   first;
			first.funnel = funnelAt(startSpot, 0);
			first.entry	 = {startSpot, startSpot, 0};
			first.best	 = score(first.funnel, first.entry);
			first.state	 = startState;
			labels.push_back(first);
			StateLabels held;
			held.ids[0] = 0;
			held.count	= 1;
			heldMap.insert(startState, held);
			open.push({first.best, nearest(startSpot), tieOf(mesh, mesh.triangle(ends.startTri), ends.start, ends.start, startSpot), 0});
			peakOpenSet = static_cast<std::int64_t>(open.size());
		}

		// Work until `budget` units are spent (an expansion kWorkPerExpansion of
		// them, the wall gate's reads and lookups theirs) or `expansionCap` labels are closed, then Running; a
		// pop that expands nothing (a goal tried at its exact walk) is still made at the
		// limit, so the same labels pop in the same order however the work is sliced.
		SearchProgress step(const View& mesh, StarMemo& stars, BeliefClearance& clearance, std::int64_t budget, std::int64_t expansionCap);

		// The answer's walk (Found): its points into `out`, and its length.
		double answer(std::vector<Point>& out) {
			return walkCorridor(goalLabel, labels[static_cast<std::size_t>(goalLabel)].goal, out);
		}
		std::int32_t answerGoal() const { return labels[static_cast<std::size_t>(goalLabel)].goal; }

		std::int64_t nodesExpanded = 0; // labels popped and closed (each expanded once)
		std::int64_t peakOpenSet   = 0;
		bool		 limited	   = false; // a corridor was left untried for the cost cap

	  private:
		static constexpr int kStartEntry = 3;
		static std::int32_t	 stateId(std::int32_t tri, int entry) { return tri * 4 + entry; }

		std::uint64_t tieOf(const View& mesh, const NavTriangle& t, const Point& entryFrom, const Point& entryTo, const Spot& apex) const {
			return Surface::tieKey({mesh.vertex(t.v[0]), mesh.vertex(t.v[1]), mesh.vertex(t.v[2])}, {entryFrom, entryTo}, apex);
		}

		double score(const Funnel<Spot>& f, const Portal<Spot>& portal) const {
			double best = walkVia(surface, f, portal, goalSpots[0]);
			for (std::size_t k = 1; k < goalSpots.size(); ++k) {
				best = std::min(best, walkVia(surface, f, portal, goalSpots[k]));
			}
			return best;
		}

		double nearest(const Spot& p) const {
			double best = surface.distance(p, goalSpots[0]);
			for (std::size_t k = 1; k < goalSpots.size(); ++k) {
				best = std::min(best, surface.distance(p, goalSpots[k]));
			}
			return best;
		}

		bool holdsGoal(std::int32_t tri) const { return std::find(ends.goalTris.begin(), ends.goalTris.end(), tri) != ends.goalTris.end(); }

		// Expands no neighbour when popped: a goal's walk already pulled exactly, or a
		// corridor in the triangle every goal is in.
		bool expandsNothing(const Label<Spot>& label, std::int32_t tri) const { return label.exact || (goalsShareTriangle && holdsGoal(tri)); }

		const StateLabels* heldAt(std::int32_t key) const { return heldMap.find(key); }

		// Every triangle round corner i of t: what the corner's star and walls answer depends on.
		void touchFan(const View& mesh, std::int32_t t, int i) {
			const std::uint32_t v = mesh.triangle(t).v[i];
			std::int32_t cur = t;
			int			 li	 = i;
			bool		 boundary = false;
			for (;;) {
				touched.add(cur);
				const std::int32_t nb = mesh.triangle(cur).neighbor[(li + 2) % 3];
				if (nb < 0) {
					boundary = true;
					break;
				}
				if (nb == t) {
					break;
				}
				const NavTriangle& next = mesh.triangle(nb);
				li						= next.v[0] == v ? 0 : (next.v[1] == v ? 1 : 2);
				cur						= nb;
			}
			cur = t;
			li	= i;
			while (boundary) {
				const std::int32_t nb = mesh.triangle(cur).neighbor[li];
				if (nb < 0 || nb == t) {
					break;
				}
				touched.add(nb);
				const NavTriangle& next = mesh.triangle(nb);
				li						= next.v[0] == v ? 0 : (next.v[1] == v ? 1 : 2);
				cur						= nb;
			}
		}

		void advance(std::int32_t li, Funnel<Spot>& funnel, const Portal<Spot>& step, const Spot& a, const Spot& b);
		double walkCorridor(std::int32_t li, std::int32_t goal, std::vector<Point>& points);

		Surface				 surface;
		Ends<Point>			 ends;
		const SearchBelief&	 belief;
		Touched&			 touched;
		std::int64_t		 diameterMm	  = 0;
		std::int64_t		 radiusMm	  = 0;
		double				 radius		  = 0.0;
		double				 costCap	  = 0.0;
		Spot				 startSpot{};
		std::vector<Spot>	 goalSpots;
		bool				 goalsShareTriangle = true;
		std::int32_t		 goalLabel			= -1;

		LabelPages<Spot>												 labels;
		std::priority_queue<Node, std::vector<Node>, NodeWorse>			 open;
		IncrementalHashMap<std::int32_t, StateLabels, IdHash>  heldMap; // by state
		CornerAnswers										   corners;
		std::vector<Portal<Spot>>							   replay;
		std::vector<Point>									   points; // a candidate corridor's string-pull
	};

	// Pull one more portal into the funnel of label li's corridor. When the path bends at
	// a bound, the bound becomes the apex and the funnel restarts there with this portal
	// alone: looser than the string-pull's, which would resume with every portal after
	// the one that set the bound, so its scores stay lower bounds while every walk
	// through this portal must round the bound, which holds while the bound and the
	// apex lie on this portal's near side (left of its edge (a, b), the side of the
	// triangle the step leaves). Wrapping a wall's end the portals turn past half a
	// turn, and either can lie beyond the portal's line, where the restart over-scores:
	// then the pull resumes as the string-pull does, with the portals since the bound,
	// found back along the corridor's labels. Sides are read against the edge, not the
	// portal: one pulled in from both ends can shrink to a point.
	template <typename View>
	void Sweep<View>::advance(std::int32_t li, Funnel<Spot>& funnel, const Portal<Spot>& step, const Spot& a, const Spot& b) {
		if (narrow(surface, funnel, step)) {
			return;
		}
		// The bound the string-pull bends at: the left one when the step's right end
		// crosses it; else the right one, which is the step's own right end when that end
		// tightened the cone before the left end crossed it.
		const bool		   rightTightens	= surface.turn(funnel.apex, funnel.right, step.right) <= 0.0;
		const bool		   rightCrossesLeft = rightTightens && !surface.same(funnel.apex, funnel.right) && surface.turn(funnel.apex, funnel.left, step.right) <= 0.0;
		const Spot		   bound			= rightCrossesLeft ? funnel.left : (rightTightens ? step.right : funnel.right);
		const std::int32_t from				= rightCrossesLeft ? funnel.leftFrom : (rightTightens ? step.label : funnel.rightFrom);
		replay.assign(1, step);
		if (surface.turn(a, b, bound) >= 0.0 && surface.turn(a, b, funnel.apex) >= 0.0) {
			pull(surface, funnel, replay, nullptr);
			return;
		}
		// Bending at the step's own end leaves no portal after it to resume with.
		replay.clear();
		if (from != step.label) {
			for (std::int32_t at = li; at > 0 && at != from; at = labels[static_cast<std::size_t>(at)].cameFrom) {
				replay.push_back(labels[static_cast<std::size_t>(at)].entry);
			}
			std::reverse(replay.begin(), replay.end());
			replay.push_back(step);
		}
		funnel.length += surface.distance(funnel.apex, bound);
		funnel.apex		 = bound;
		funnel.left		 = bound;
		funnel.right	 = bound;
		funnel.apexFrom	 = from;
		funnel.leftFrom	 = from;
		funnel.rightFrom = from;
		pull(surface, funnel, replay, nullptr);
	}

	// The string-pull of label li's corridor to goal `goal`, every portal from the start:
	// its points into `points`, and its length.
	template <typename View>
	double Sweep<View>::walkCorridor(std::int32_t li, std::int32_t goal, std::vector<Point>& out) {
		const Spot goalSpot = goalSpots[static_cast<std::size_t>(goal)];
		replay.clear();
		for (std::int32_t at = li; at >= 0; at = labels[static_cast<std::size_t>(at)].cameFrom) {
			const Label<Spot>& label = labels[static_cast<std::size_t>(at)];
			if (label.cameFrom >= 0) {
				replay.push_back(label.entry);
			}
		}
		std::reverse(replay.begin(), replay.end());
		replay.push_back({goalSpot, goalSpot, -1});
		out.assign(1, ends.start);
		Funnel<Spot> taut = funnelAt(startSpot, -1);
		pull(surface, taut, replay, &out);
		appendTaut<Surface>(out, ends.goals[static_cast<std::size_t>(goal)]);
		return lengthTo(surface, taut, goalSpot);
	}

	template <typename View>
	SearchProgress Sweep<View>::step(const View& mesh, StarMemo& stars, BeliefClearance& clearance, std::int64_t budget, std::int64_t expansionCap) {
		const auto		   spent  = [&] { return nodesExpanded * kWorkPerExpansion + clearance.work(); };
		const std::int64_t before = spent();
		while (!open.empty()) {
			const Node		   cur = open.top();
			const std::int32_t li  = cur.label;
			if (labels[static_cast<std::size_t>(li)].closed || cur.f != labels[static_cast<std::size_t>(li)].best) {
				open.pop();
				continue; // stale entry (we push duplicates instead of decrease-key)
			}
			const std::int32_t s	 = labels[static_cast<std::size_t>(li)].state;
			const std::int32_t ti	 = s / 4;
			const int		   entry = s % 4;
			if ((spent() - before >= budget || nodesExpanded >= expansionCap) && !expandsNothing(labels[static_cast<std::size_t>(li)], ti)) {
				return SearchProgress::Running;
			}
			open.pop();
			// Scores pop in order and bound costs from below: past the cap nothing open can
			// cost the cap or less.
			if (cur.f > costCap) {
				limited = true;
				return SearchProgress::Exhausted;
			}
			labels[static_cast<std::size_t>(li)].closed = true;
			++nodesExpanded; // a label closed exactly once: one real expansion
			if (holdsGoal(ti)) {
				// The score is a bound; the corridor's taut length to a goal is exact. Only a
				// label whose exact length is still the least in the open set is accepted.
				if (labels[static_cast<std::size_t>(li)].exact) {
					goalLabel = li;
					return SearchProgress::Found;
				}
				std::int32_t pick	= -1;
				double		 length = 0.0;
				for (std::size_t k = 0; k < ends.goalTris.size(); ++k) {
					if (ends.goalTris[k] == ti) {
						const double walk = walkCorridor(li, static_cast<std::int32_t>(k), points);
						if (pick < 0 || walk < length) {
							pick   = static_cast<std::int32_t>(k);
							length = walk;
						}
					}
				}
				if (goalsShareTriangle) {
					Label<Spot>& at = labels[static_cast<std::size_t>(li)];
					at.exact  = true;
					at.closed = false;
					at.goal	  = pick;
					if (length > at.best) {
						at.best = length;
						open.push({length, cur.near, cur.tie, li});
						--nodesExpanded;
						continue;
					}
					goalLabel = li;
					return SearchProgress::Found;
				}
				// Goals lie elsewhere too: the walk to this one waits as a label of its own
				// while the corridor goes on.
				Label<Spot> walk = labels[static_cast<std::size_t>(li)];
				walk.exact	= true;
				walk.closed = false;
				walk.goal	= pick;
				walk.best	= std::max(length, walk.best);
				const std::int32_t id = static_cast<std::int32_t>(labels.size());
				labels.push_back(walk);
				if (length <= cur.f) {
					labels[static_cast<std::size_t>(id)].closed = true;
					goalLabel									  = id;
					return SearchProgress::Found;
				}
				open.push({walk.best, cur.near, cur.tie, id});
				peakOpenSet = std::max(peakOpenSet, static_cast<std::int64_t>(open.size()));
			}

			const NavTriangle& tri	  = mesh.triangle(ti);
			const Funnel<Spot> funnel = labels[static_cast<std::size_t>(li)].funnel;
			auto			   cornerAt = [&](int i) {
				return corners.at(mesh, stars, ti, i, belief, [&] { touchFan(mesh, ti, i); });
			};
			for (int e = 0; e < 3; ++e) {
				if (e == entry) {
					continue; // U-turn back through the entry edge: never on a taut path
				}
				const std::int32_t nb = tri.neighbor[e];
				if (nb < 0) {
					continue;
				}
				touched.add(nb);
				// Belief gate: skip a neighbor this agent may not cross. The only place
				// truth/belief changes routing; the funnel below is untouched.
				if (!traversable(mesh, nb, belief)) {
					continue;
				}
				// Width gate (intra-triangle squeeze): to leave `ti` via edge e having
				// entered by `entry`, the disc must clear the Demyen width of the edge
				// pair meeting at their shared apex. The start state has no entry edge,
				// so nothing to clear inside the start triangle.
				const int apex = entry != kStartEntry ? apexVertexOfEdgePair(entry, e) : -1;
				if (apex >= 0 && !widthAdmits(tri, apex, diameterMm)) {
					continue;
				}
				// Width gate (door portal): a door edge is gated by its clear width.
				if (tri.edgeOpening[e] != kNoOpening && tri.edgeClearWidthMm[e] < diameterMm) {
					continue;
				}

				// The edge of `nb` that faces `ti` is nb's entry edge for this step.
				const int back = sharedEdgeIndex(mesh.triangle(nb), ti);
				if (back < 0) {
					continue; // adjacency inconsistency; skip safely
				}
				const std::int32_t ns = stateId(nb, back);
				const StateLabels  none;
				const StateLabels* heldFound = heldAt(ns);
				const StateLabels& held		 = heldFound != nullptr ? *heldFound : none;
				if (held.count == kLabelsPerState) {
					bool anyOpen = false;
					for (int k = 0; k < held.count; ++k) {
						anyOpen = anyOpen || !labels[static_cast<std::size_t>(held.ids[static_cast<std::size_t>(k)])].closed;
					}
					if (!anyOpen) {
						continue; // full of expanded corridors: nothing this one could take over
					}
				}
				const std::int32_t label = static_cast<std::int32_t>(labels.size()); // the label a new one would take
				// A state is entered through one portal, so a corridor it holds has worked it out.
				Portal<Spot> step;
				if (held.count > 0) {
					step = labels[static_cast<std::size_t>(held.ids[0])].entry;
				} else {
					const PortalSpan<Spot> span = portalSpan(surface, mesh, ti, e, radius, cornerAt);
					step						= {span.left, span.right, label};
				}
				step.label = label;
				Funnel<Spot>		   next = funnel;
				advance(li, next, step, surface.spot(mesh.vertex(tri.v[e])), surface.spot(mesh.vertex(tri.v[(e + 1) % 3])));
				// Width gate (walls): the same squeeze measured against what this belief
				// blocks, walls included, where the stored width admits the disc, since it is
				// never wider. Skipped for the start state like the stored gate, so a walker
				// already standing in a gap can leave his triangle. Asked only once the cheaper
				// discards below have kept the step.
				auto passes = [&] { return apex < 0 || clearance.admits(mesh, ti, apex, diameterMm, radiusMm, belief, touched); };
				const double score = this->score(next, step);
				if (score > costCap) {
					limited = limited || passes();
					continue;
				}
				std::int32_t				slot   = -1; // the label this corridor takes over, if any
				bool						beaten = false;
				const std::array<double, 3> reach  = held.count > 0 ? reachOf(surface, next, step) : std::array<double, 3>{};
				// The discards that cost no width search: beaten by a corridor the state holds
				// (before this one retires any), or the state full with nothing this one may
				// take over.
				std::array<std::array<double, 3>, kLabelsPerState> otherReaches{};
				int												   dominated = 0;
				bool											   discard	 = false;
				for (int k = 0; k < held.count; ++k) {
					Label<Spot>& other = labels[static_cast<std::size_t>(held.ids[static_cast<std::size_t>(k)])];
					if (!other.reachKnown) {
						other.reach		 = reachOf(surface, other.funnel, step);
						other.reachKnown = true;
					}
					otherReaches[static_cast<std::size_t>(k)] = other.reach;
					if (other.exact ? score >= other.best : noLonger(otherReaches[static_cast<std::size_t>(k)], reach)) {
						discard = dominated < 2;
						break;
					}
					dominated += (!other.closed && !other.exact && noLonger(reach, otherReaches[static_cast<std::size_t>(k)])) ? 1 : 0;
				}
				if (!discard && dominated == 0 && held.count == kLabelsPerState) {
					discard = std::none_of(held.ids.begin(), held.ids.begin() + held.count, [&](std::int32_t id) {
						const Label<Spot>& other = labels[static_cast<std::size_t>(id)];
						return !other.closed && !other.exact && other.best > score;
					});
				}
				if (discard || !passes()) {
					continue;
				}
				for (int k = 0; k < held.count && !beaten; ++k) {
					Label<Spot>&						 other		= labels[static_cast<std::size_t>(held.ids[static_cast<std::size_t>(k)])];
					const std::array<double, 3>& otherReach = otherReaches[static_cast<std::size_t>(k)];
					// A goal label pulled exactly is known by its walk, not its funnel (whose
					// reach is a bound from a restarted cone): it beats only a corridor whose own
					// bound is no better.
					if (other.exact ? score >= other.best : noLonger(otherReach, reach)) {
						beaten = true;
					} else if (!other.closed && !other.exact && noLonger(reach, otherReach)) {
						if (slot < 0) {
							slot = held.ids[static_cast<std::size_t>(k)];
						} else {
							other.closed = true; // dominated twice over: retire it
						}
					}
				}
				if (beaten) {
					continue;
				}
				if (slot < 0 && held.count == kLabelsPerState) {
					// Full: take over the worst-scoring open corridor if this one scores better.
					// A goal label already pulled exactly is never taken over: its score is its
					// walk, and a newcomer's is only a bound that can come out longer.
					for (int k = 0; k < held.count; ++k) {
						const std::int32_t id	 = held.ids[static_cast<std::size_t>(k)];
						const Label<Spot>&	   other = labels[static_cast<std::size_t>(id)];
						if (!other.closed && !other.exact && other.best > score && (slot < 0 || other.best > labels[static_cast<std::size_t>(slot)].best)) {
							slot = id;
						}
					}
					if (slot < 0) {
						continue;
					}
				}
				Label<Spot> fresh;
				fresh.funnel   = next;
				fresh.entry	   = step;
				fresh.best	   = score;
				fresh.state	   = ns;
				fresh.cameFrom = li;
				fresh.reach		 = reach;
				fresh.reachKnown = held.count > 0;
				if (slot < 0) {
					slot = label;
					if (heldFound != nullptr) {
						StateLabels& grow = *const_cast<StateLabels*>(heldFound);
						grow.ids[static_cast<std::size_t>(grow.count++)] = label;
					} else {
						StateLabels first;
						first.ids[0] = label;
						first.count	 = 1;
						heldMap.insert(ns, first);
					}
					labels.push_back(fresh);
				} else {
					// The new corridor takes over an open label; the portal it records as
					// its own must name the label it now is.
					fresh.entry.label = slot;
					if (fresh.funnel.leftFrom == label) {
						fresh.funnel.leftFrom = slot;
					}
					if (fresh.funnel.rightFrom == label) {
						fresh.funnel.rightFrom = slot;
					}
					if (fresh.funnel.apexFrom == label) {
						fresh.funnel.apexFrom = slot;
					}
					labels[static_cast<std::size_t>(slot)] = fresh;
				}
				open.push({score, nearest(Spot((step.left + step.right) * 0.5)), tieOf(mesh, mesh.triangle(nb), mesh.vertex(tri.v[e]), mesh.vertex(tri.v[(e + 1) % 3]), next.apex), slot});
				const std::int64_t sz = static_cast<std::int64_t>(open.size());
				if (sz > peakOpenSet) {
					peakOpenSet = sz;
				}
			}
		}
		return SearchProgress::Exhausted;
	}

	template <typename View>
	std::int32_t standingOn(const View& mesh, const typename View::Point& p, const BeliefFilter& belief) {
		const PathSurface<View> surface(mesh, p);
		const View				from = surface.reading(mesh);
		const std::int32_t		tri	 = standOn(from, surface.locate(from, p), surface.local(p), belief, [](std::int32_t) {});
		return tri >= 0 && traversable(from, tri, belief) ? tri : -1;
	}

	template <typename View>
	typename PathSearch<View>::Result pathOver(
		const View&					view,
		const typename View::Point& start,
		const typename View::Point& goal,
		std::int64_t				agentRadiusMm,
		const BeliefFilter&			belief,
		const PathLimits&			limits
	) {
		assert(view.widthsCurrent() && "pathThrough: corridor widths lag behind a patch");
		if (!view.widthsCurrent()) {
			return {}; // stale widths could route a disc through a gap it does not fit
		}
		SearchBelief held = copyBelief(belief);
		// A goal in another connected component costs no search. Sound for every disc and
		// belief: labels read every wall open. Labels describe the whole mesh, so this
		// belongs to a call that answers at once, never to a PathSearch that carries on
		// across patches.
		const MeshComponents* components = view.components();
		if (components != nullptr) {
			auto					ignore = [](std::int32_t) {};
			const PathSurface<View> surface(view, start);
			const View				from	 = surface.reading(view);
			const std::int32_t		startTri = standOn(from, surface.locate(from, start), surface.local(start), held, ignore);
			const std::int32_t		goalTri	 = standOn(from, surface.locate(from, goal), surface.local(goal), held, ignore);
			if (startTri >= 0 && goalTri >= 0 && startTri != goalTri && traversable(view, startTri, held) && traversable(view, goalTri, held) &&
				!components->sameComponent(startTri, goalTri)) {
				return {};
			}
		}
		PathSearch<View> search({start, {goal}, agentRadiusMm, std::move(held), limits.maxCost, 0});
		search.step(view, limits.maxWork == 0 ? kRunToEnd : limits.maxWork);
		return search.result();
	}

} // namespace geometry::nav::search

namespace geometry::nav {

	template <typename View> struct PathSearch<View>::Impl {
		using Surface = search::PathSurface<View>;
		using Sweep	  = search::Sweep<View>;

		explicit Impl(Args argsIn) : args(std::move(argsIn)) {}

		Args		   args;
		SearchProgress progress = SearchProgress::Running;
		bool		   begun	= false;
		Result		   answer;
		std::int32_t   goal = -1;
		search::Touched			touched;
		search::StarMemo		stars;
		search::BeliefClearance clearance;
		// Work units charged to step's callers (an expansion kWorkPerExpansion of them, the
		// wall gate's reads and lookups theirs). A step is charged at most its grant and one
		// expansion; what its last expansion read past that is charged to the steps after it.
		std::int64_t billed = 0;
		// What the search measures on, and each goal as it reads it.
		std::optional<Surface> surface;
		std::vector<Point>	   goalsFrom;
		double				   costCap = 0.0; // args.maxCost, or less where the surface is smaller
		// Where the ends stand: the start's triangle, and for each goal still in the search
		// its index in args.goals and its triangle.
		std::int32_t			  startTri = -1;
		std::vector<std::int32_t> liveGoals;
		std::vector<std::int32_t> goalTris;
		// The goal-side phase while it runs, then the search from the start.
		std::unique_ptr<Sweep> phase;
		std::unique_ptr<Sweep> forward;
		std::int64_t		   phaseExpanded = 0; // a phase given up
		std::int64_t		   phasePeak	 = 0;

		void end(SearchProgress how, PathStop stop) {
			progress	= how;
			answer.stop = stop;
		}

		search::Ends<Point> forwardEnds() const {
			search::Ends<Point> ends{surface->local(args.start), startTri, {}, goalTris};
			for (const std::int32_t g : liveGoals) {
				ends.goals.push_back(goalsFrom[static_cast<std::size_t>(g)]);
			}
			return ends;
		}

		void begin(const View& meshIn) {
			begun						= true;
			const SearchBelief& belief	= args.belief;
			auto				touch	= [&](std::int32_t t) { touched.add(t); };
			surface.emplace(meshIn, args.start);
			const View	mesh = surface->reading(meshIn);
			const Point start = surface->local(args.start);
			costCap = surface->costCap(args.maxCost);
			// An end on a face this belief cannot cross (a start inside a wall the agent knows
			// blocks) has no path: without this, A* could exit a blocked start through a floor
			// neighbor and "escape" a wall.
			startTri	   = search::standOn(mesh, surface->locate(mesh, args.start), start, belief, touch);
			bool beyondCap = false;
			for (std::size_t g = 0; g < args.goals.size(); ++g) {
				goalsFrom.push_back(surface->local(args.goals[g]));
				// No walk within the cap reaches a goal farther than it in a straight line.
				if (surface->capsReach() && surface->distance(surface->spot(start), surface->spot(goalsFrom.back())) > costCap + 1.0) {
					beyondCap = true;
					continue;
				}
				const std::int32_t tri = search::standOn(mesh, surface->locate(mesh, args.goals[g]), goalsFrom.back(), belief, touch);
				if (tri >= 0 && search::traversable(mesh, tri, belief)) {
					liveGoals.push_back(static_cast<std::int32_t>(g));
					goalTris.push_back(tri);
				}
			}
			if (startTri < 0 || !search::traversable(mesh, startTri, belief) || liveGoals.empty()) {
				end(SearchProgress::Exhausted, beyondCap && liveGoals.empty() && startTri >= 0 ? PathStop::LimitReached : PathStop::NoPath);
				return;
			}
			if (liveGoals.size() == 1 && goalTris[0] == startTri) {
				const Point& to		= goalsFrom[static_cast<std::size_t>(liveGoals[0])];
				const double length = surface->distance(surface->spot(start), surface->spot(to));
				if (length > costCap + 1.0) {
					end(SearchProgress::Exhausted, PathStop::LimitReached);
					return;
				}
				end(SearchProgress::Found, PathStop::Found);
				goal			 = liveGoals[0];
				answer.reachable = true;
				answer.points	 = {surface->global(start), surface->global(to)};
				answer.cost		 = length;
				return;
			}
			if (liveGoals.size() == 1 && args.goalSidePhase > 0) {
				search::Ends<Point> back{goalsFrom[static_cast<std::size_t>(liveGoals[0])], goalTris[0], {start}, {startTri}};
				phase = std::make_unique<Sweep>(*surface, mesh, std::move(back), args.agentRadiusMm, belief, costCap, touched);
			} else {
				forward = std::make_unique<Sweep>(*surface, mesh, forwardEnds(), args.agentRadiusMm, belief, costCap, touched);
			}
		}

		// Work units done: every expansion and everything the wall gate asked.
		std::int64_t done() const { return expanded() * kWorkPerExpansion + clearance.work(); }

		void bill(std::int64_t grant) { billed = std::min(done(), billed + grant + kWorkPerExpansion); }

		void count(Result& result) const {
			result.work				 = static_cast<std::uint32_t>(billed / kWorkPerExpansion);
			result.clearanceSearches = clearance.searches;
			result.clearanceReads = clearance.reads;
			result.clearanceLookups = clearance.lookups;
		}

		void finish(Sweep& sweep, SearchProgress how, bool fromGoal) {
			answer.nodesExpanded = phaseExpanded + sweep.nodesExpanded;
			answer.peakOpenSet	 = std::max(phasePeak, sweep.peakOpenSet);
			if (how == SearchProgress::Found) {
				end(how, PathStop::Found);
				answer.cost		 = sweep.answer(answer.points);
				answer.reachable = true;
				for (Point& point : answer.points) {
					point = surface->global(point);
				}
				if (fromGoal) {
					std::reverse(answer.points.begin(), answer.points.end());
					goal = liveGoals[0];
				} else {
					goal = liveGoals[static_cast<std::size_t>(sweep.answerGoal())];
				}
			} else {
				// Every corridor tried and none reaches, unless the cost cap left some untried.
				end(how, sweep.limited ? PathStop::LimitReached : PathStop::NoPath);
			}
			phase.reset();
			forward.reset();
		}

		SearchProgress step(const View& meshIn, std::uint32_t n) {
			if (progress != SearchProgress::Running) {
				return progress;
			}
			assert(meshIn.widthsCurrent() && "SearchState: corridor widths lag behind a patch");
			if (!meshIn.widthsCurrent()) {
				return progress; // stale widths could route a disc through a gap it does not fit
			}
			if (!begun) {
				begin(meshIn);
				if (progress != SearchProgress::Running) {
					count(answer);
					return progress;
				}
			}
			const View		   mesh	 = surface->reading(meshIn);
			const std::int64_t grant = static_cast<std::int64_t>(n) * kWorkPerExpansion;
			const std::int64_t owed	 = done() - billed;
			if (owed >= grant) {
				billed += grant;
				return progress;
			}
			std::int64_t left = grant - owed;
			if (phase != nullptr) {
				const std::int64_t	 before = done();
				const SearchProgress how	= phase->step(mesh, stars, clearance, left, args.goalSidePhase);
				if (how != SearchProgress::Running) {
					finish(*phase, how, true);
					bill(grant);
					count(answer);
					return progress;
				}
				left -= std::min(left, done() - before);
				if (phase->nodesExpanded < static_cast<std::int64_t>(args.goalSidePhase)) {
					bill(grant);
					return progress;
				}
				phaseExpanded = phase->nodesExpanded;
				phasePeak	  = phase->peakOpenSet;
				phase.reset();
				forward = std::make_unique<Sweep>(*surface, mesh, forwardEnds(), args.agentRadiusMm, args.belief, costCap, touched);
			}
			const SearchProgress how = forward->step(mesh, stars, clearance, left, std::numeric_limits<std::int64_t>::max());
			if (how != SearchProgress::Running) {
				finish(*forward, how, false);
			}
			bill(grant);
			if (progress != SearchProgress::Running) {
				count(answer);
			}
			return progress;
		}

		std::int64_t expanded() const {
			if (progress != SearchProgress::Running) {
				return answer.nodesExpanded;
			}
			return phaseExpanded + (phase != nullptr ? phase->nodesExpanded : 0) + (forward != nullptr ? forward->nodesExpanded : 0);
		}
	};

	template <typename View>
	PathSearch<View>::PathSearch(Args args) : impl(std::make_unique<Impl>(std::move(args))) {}
	template <typename View>
	PathSearch<View>::PathSearch(PathSearch&&) noexcept			= default;
	template <typename View>
	PathSearch<View>& PathSearch<View>::operator=(PathSearch&&) noexcept = default;
	template <typename View>
	PathSearch<View>::~PathSearch()									= default;

	template <typename View>
	SearchProgress PathSearch<View>::step(const View& mesh, std::uint32_t expansions) {
		return impl->step(mesh.resolved(), expansions);
	}

	template <typename View>
	SearchProgress PathSearch<View>::progress() const {
		return impl->progress;
	}

	template <typename View>
	typename PathSearch<View>::Result PathSearch<View>::result() const {
		if (impl->progress != SearchProgress::Running) {
			return impl->answer;
		}
		Result stopped;
		stopped.stop		  = PathStop::LimitReached;
		stopped.nodesExpanded = impl->expanded();
		impl->count(stopped);
		stopped.peakOpenSet	  = std::max({impl->phasePeak, impl->phase != nullptr ? impl->phase->peakOpenSet : 0, impl->forward != nullptr ? impl->forward->peakOpenSet : 0});
		return stopped;
	}

	template <typename View>
	std::int32_t PathSearch<View>::goalIndex() const {
		return impl->progress == SearchProgress::Found ? impl->goal : -1;
	}

	template <typename View>
	std::int64_t PathSearch<View>::expansions() const {
		return impl->expanded();
	}

	template <typename View>
	std::int64_t PathSearch<View>::work() const {
		return impl->billed / kWorkPerExpansion;
	}

	template <typename View>
	std::span<const std::int32_t> PathSearch<View>::touchedTriangles() const {
		return impl->touched.ids;
	}

	template <typename View>
	bool PathSearch<View>::touches(std::int32_t triangle) const {
		return impl->touched.has(triangle);
	}

	template <typename View>
	void PathSearch<View>::restart() {
		impl = std::make_unique<Impl>(std::move(impl->args));
	}

	template <typename View>
	const typename PathSearch<View>::Args& PathSearch<View>::args() const {
		return impl->args;
	}

} // namespace geometry::nav
