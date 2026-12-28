#pragma once

#include "../core/IncrementalHashMap.h"
#include "CorridorWidth.h"
#include "MeshComponents.h"
#include "NavMesh.h"
#include "PathQuery.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <numbers>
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
//   PathSurface(view, start), locate(view, point)
//   spot(point), rounded(spot), same(a, b), distance(a, b)
//   turn(a, b, c)       above zero when c is left of the line from a to b, zero on it. What the
//                       string-pull bends by.
//   lean(a, b, c)       the same to within rounding, and linear in c. Only bounds read it.
//   pulledIn(from, to, offset, half)
//                       the spot `offset` from `from` toward `to`, and no further than `to`, or than
//                       the middle with `half`
//   shortestCrossing(a, b, from, target)
//                       the spot of [a, b] where the walk from -> spot -> target is shortest
//   pastSight(apex, a, b, target)
//                       too far apart for a bound through [a, b]; the straight distance is the bound
//   Leg, legBetween(a, aLeft, b, bLeft)
//                       the straight walk, from one spot to another, that has a that far on its left and b
//                       that far, neither more than the radius, below zero on its right. a and b are apart.
//   beside(leg, spot)   where a spot is: how far along from the leg's start, beyond its end, and left of it
//   turned(center, spot, cosine, sine)
//                       a spot near `center` turned round it to the left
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
	template <typename Belief>
	inline bool isClosed(const Belief& belief, std::uint64_t opening) {
		return belief.closedOpenings != nullptr &&
			   std::binary_search(belief.closedOpenings->begin(), belief.closedOpenings->end(), opening);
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
		// faceBlocker > 0: a blocker's id, or a blocker group's tag. An unseen one is absent
		// (walkable); a seen one blocks unless this very face is a door span through it that is
		// not closed to the agent and, for a belief, that he knows.
		if (!knowsBlocker(mesh, t.faceBlocker, belief)) {
			return true;
		}
		if (t.faceOpening == kNoOpening) {
			return false;
		}
		const auto opening = static_cast<std::uint64_t>(t.faceOpening);
		return (knowsAll(belief) || knowsOpening(belief, opening)) && !isClosed(belief, opening);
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
	// a disc must keep clear of is pulled in along the edge (see portalSpan), which is
	// what the search scores a corridor by; DiscWalk writes out the walk that keeps clear.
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
		double		 length = 0.0;
		std::int32_t leftFrom  = -1;
		std::int32_t rightFrom = -1;
	};

	template <typename Spot>
	inline Funnel<Spot> funnelAt(const Spot& p, std::int32_t state) {
		return {p, p, p, 0.0, state, state};
	}

	// Whether a portal's right end, inside the right bound, is past the left one, and the same the
	// other way round. An end that is the bound already is not: from an apex on a portal the bounds
	// are half a turn apart, which turn() reads as no angle at all.
	template <typename Surface, typename Spot>
	inline bool crossesLeft(const Surface& surface, const Funnel<Spot>& funnel, const Spot& right) {
		return !surface.same(funnel.apex, funnel.right) && !surface.same(funnel.right, right) &&
			   surface.turn(funnel.apex, funnel.left, right) <= 0.0;
	}
	template <typename Surface, typename Spot>
	inline bool crossesRight(const Surface& surface, const Funnel<Spot>& funnel, const Spot& right, const Spot& left) {
		return !surface.same(funnel.apex, funnel.left) && !surface.same(funnel.left, left) && surface.turn(funnel.apex, right, left) >= 0.0;
	}

	// One portal into a funnel that needs no bend for it: narrow the bounds and say so,
	// or leave the funnel as it was and say a bend is due.
	template <typename Surface, typename Spot>
	inline bool narrow(const Surface& surface, Funnel<Spot>& f, const Portal<Spot>& p) {
		const bool rightTightens = surface.turn(f.apex, f.right, p.right) <= 0.0;
		if (rightTightens && crossesLeft(surface, f, p.right)) {
			return false;
		}
		const bool leftTightens = surface.turn(f.apex, f.left, p.left) >= 0.0;
		const Spot right	   = rightTightens ? p.right : f.right;
		if (leftTightens && crossesRight(surface, f, right, p.left)) {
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

	// Mononen's "simple stupid funnel" string-pull of `portals` into `f`, whose bounds are its
	// apex or from `portals`: each portal narrows the cone, and one wholly past a bound bends
	// the path at that bound, which becomes the apex; the pull then resumes from the portal
	// after the one that bound came from. `onBend` is told the funnel after each bend, and whether the bend
	// is at the left bound. Returns how
	// many portals it read, those it went back over again included.
	template <typename Surface, typename Spot, typename OnBend>
	inline std::int64_t pull(const Surface& surface, Funnel<Spot>& f, const std::vector<Portal<Spot>>& portals, OnBend&& onBend) {
		std::int64_t leftIdx = -1;
		std::int64_t rightIdx = -1;
		std::int64_t read = 0;
		auto		 bendAt = [&](const Spot& p, std::int32_t from, std::int64_t idx, bool isLeft) {
			f.length += surface.distance(f.apex, p);
			f.apex = p;
			f.left		= p;
			f.right		= p;
			f.leftFrom	= from;
			f.rightFrom = from;
			leftIdx		= idx;
			rightIdx	= idx;
			onBend(f, isLeft);
			return idx + 1;
		};
		for (std::int64_t i = 0; i < static_cast<std::int64_t>(portals.size()); ++i) {
			const Portal<Spot>& p = portals[static_cast<std::size_t>(i)];
			++read;
			// Tighten the right bound.
			if (surface.turn(f.apex, f.right, p.right) <= 0.0) {
				if (!crossesLeft(surface, f, p.right)) {
					f.right		= p.right;
					f.rightFrom = p.label;
					rightIdx	= i;
				} else {
					// Right crosses left: the left bound becomes the apex.
					i = bendAt(f.left, f.leftFrom, leftIdx, true) - 1;
					continue;
				}
			}
			// Tighten the left bound.
			if (surface.turn(f.apex, f.left, p.left) >= 0.0) {
				if (!crossesRight(surface, f, f.right, p.left)) {
					f.left	   = p.left;
					f.leftFrom = p.label;
					leftIdx	   = i;
				} else {
					// Left crosses right: the right bound becomes the apex.
					i = bendAt(f.right, f.rightFrom, rightIdx, false) - 1;
					continue;
				}
			}
		}
		return read;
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

	// What following corridors has cost a search: the portals its string-pulls read, a portal again
	// each time a pull goes back over it, and the pairs of stretches it compared.
	struct CorridorWork {
		std::int64_t portals = 0;
		std::int64_t stretches = 0;

		std::int64_t work() const { return portals * kWorkPerPortalPulled + stretches * kWorkPerStretchCompared; }
	};

	// The shortest walk of a corridor to a point of its last portal bends last at one corner for
	// every point of a stretch of that portal. The stretches follow each other from the portal's
	// left end to its right.
	template <typename Spot>
	struct Stretch {
		Spot   corner;
		double length; // of the walk to the corner
		double end;	   // of the stretch, as a share of the way from the portal's left end to its right
	};

	// A search label: one corridor's funnel reaching a state (triangle, entry edge),
	// with the portal it entered by and the label it came from.
	template <typename Spot> struct Label {
		Funnel<Spot> funnel;
		Portal<Spot> entry;
		double		 best	  = 0.0;
		std::int32_t state	  = -1;
		std::int32_t cameFrom = -1;
		std::int32_t next = -1; // the next label at its state
		bool		 closed	  = false;
		bool		 exact	  = false; // best is the corridor's taut length to goal `goal`
		std::int32_t goal	  = -1;
		// Its walks to its entry, in Sweep::kept, worked out once another corridor has come to its state.
		std::span<const Stretch<Spot>> stretches;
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

	// The stretches of labels, each label's side by side, in pages that never move.
	template <typename Spot>
	class StretchPages {
	  public:
		std::span<const Stretch<Spot>> keep(std::span<const Stretch<Spot>> stretches) {
			if (stretches.size() > room) {
				room = std::max(kPageSize, stretches.size());
				pages.push_back(std::make_unique_for_overwrite<Stretch<Spot>[]>(room));
				next = pages.back().get();
			}
			const std::span<const Stretch<Spot>> kept(next, stretches.size());
			next = std::copy(stretches.begin(), stretches.end(), next);
			room -= stretches.size();
			return kept;
		}

	  private:
		static constexpr std::size_t kPageSize = 64;

		std::vector<std::unique_ptr<Stretch<Spot>[]>> pages;
		Stretch<Spot>*								  next = nullptr;
		std::size_t									  room = 0; // left in the last page
	};

	// Is the walk by `one` at least as short as the walk by `other` to every point from `from` to
	// `to`, on `portal`, when it is to those two? The difference between a point's distances from
	// two corners has a turning point only where the point sees both at one angle to the portal.
	// With both on one side of the portal that is where the line through them crosses it, and
	// `one` loses there only if it is the farther. With one on each side it is where the line
	// through one and the other's mirror image does, which isn't worth working out. Either way
	// the difference is never more than the corners are apart.
	template <typename Surface, typename Spot>
	inline bool staysNoLonger(
		const Surface&		 surface,
		const Portal<Spot>&	 portal,
		const Stretch<Spot>& one,
		const Stretch<Spot>& other,
		const Spot&			 from,
		const Spot&			 to
	) {
		if (surface.same(one.corner, other.corner)) {
			return true;
		}
		const double oneSide = surface.lean(portal.left, portal.right, one.corner);
		const double otherSide = surface.lean(portal.left, portal.right, other.corner);
		if (oneSide * otherSide >= 0.0 &&
			(std::abs(oneSide) <= std::abs(otherSide) ||
			 surface.lean(one.corner, other.corner, from) * surface.lean(one.corner, other.corner, to) >= 0.0)) {
			return true;
		}
		return one.length + surface.distance(one.corner, other.corner) <= other.length;
	}

	// Is a corridor with stretches `one` at least as short as one with `other` to every point of
	// `portal`? Then whatever way goes on from there is no longer by the first. Adds the pairs of
	// stretches it looked at to `compared`.
	template <typename Surface, typename Spot>
	inline bool noLonger(
		const Surface&				   surface,
		const Portal<Spot>&			   portal,
		std::span<const Stretch<Spot>> one,
		std::span<const Stretch<Spot>> other,
		std::int64_t&				   compared
	) {
		const auto isAt = [&](const Stretch<Spot>& first, const Stretch<Spot>& second, const Spot& point) {
			return first.length + surface.distance(first.corner, point) <= second.length + surface.distance(second.corner, point);
		};
		++compared;
		if (!isAt(one.front(), other.front(), portal.left) || !isAt(one.back(), other.back(), portal.right)) {
			return false;
		}
		const Spot	across = portal.right - portal.left;
		Spot		from = portal.left;
		std::size_t i = 0;
		std::size_t j = 0;
		for (;; ++compared) {
			const bool	 isLast = i + 1 == one.size() && j + 1 == other.size();
			const double end = std::min(one[i].end, other[j].end);
			const Spot	 to = isLast ? portal.right : portal.left + across * end;
			if ((!isLast && !isAt(one[i], other[j], to)) || !staysNoLonger(surface, portal, one[i], other[j], from, to)) {
				return false;
			}
			if (isLast) {
				return true;
			}
			const bool oneEnds = i + 1 < one.size() && one[i].end <= end;
			const bool otherEnds = j + 1 < other.size() && other[j].end <= end;
			i += oneEnds ? 1 : 0;
			j += otherEnds ? 1 : 0;
			from = to;
		}
	}

	// Where the string-pull bends a corridor's walk: at a vertex of the mesh, the left or the right end of a portal. The funnel's
	// left is the walker's right.
	struct VertexBend {
		std::uint32_t vertex;
		bool		  isLeft;
	};

	// The walk of a chosen corridor as a disc takes it: the shortest that stays the disc's radius from the corners it must keep
	// clear of. The string-pull's portals are pulled in along their edges, which keeps a walk that crosses an edge aslant much
	// closer to its corner than that. So the search scores by them, and this writes the walk out.
	//
	// It holds the walk as the circles it bends round, each on its left or its right, joined by the straight legs that touch
	// both. It starts with the string-pull's bends, and goes on until nothing changes: a circle the walk would bend round the
	// wrong way goes, and the corner that a leg cuts deepest into is put in between the leg's two ends. The walk is then the
	// shortest round its circles, and clear of the rest. It ends because a corner is put in kMostInsertions times at most,
	// circles only shrink, each to half of one of a few distances, and between those a circle goes or a leg is done with.
	//
	// The leg between two circles bulges out of the corridor by up to a radius, so the corners beside the corridor count too,
	// found through the edges near the leg. In a gap narrower than the two circles across it, both shrink to meet in its middle.
	template <typename View> class DiscWalk {
	  public:
		using Surface = PathSurface<View>;
		using Point = typename Surface::Point;
		using Spot = typename Surface::Spot;

		// `corridor` holds the search's states from the start's triangle to the goal's.
		DiscWalk(
			const Surface&				  surface,
			const View&					  mesh,
			const SearchBelief&			  belief,
			std::int64_t				  agentRadiusMm,
			std::span<const std::int32_t> corridor,
			StarMemo&					  stars,
			CornerAnswers&				  answers,
			Touched&					  touched
		)
			: surface(surface),
			  mesh(mesh),
			  belief(belief),
			  diameterMm(discDiameterMm(agentRadiusMm)),
			  radius(static_cast<double>(agentRadiusMm)),
			  corridor(corridor),
			  stars(stars),
			  answers(answers),
			  touched(touched) {}

		void write(const Point& start, const Point& goal, std::span<const VertexBend> bends, std::vector<Point>& out) {
			circles.push_back({surface.spot(start)});
			circles.push_back({surface.spot(goal)});
			readCorridor();
			walk.push_back({kStart});
			for (const VertexBend& bend : bends) {
				if (const std::int32_t* at = circleOf.find(bend.vertex)) { // else on a way out and back
					measure(*at, bend.isLeft ? -1.0 : 1.0);
					walk.push_back({*at});
				}
			}
			walk.push_back({kGoal});
			if (radius > 0.0) {
				tighten();
			}
			out.assign(1, start);
			for (std::size_t i = 1; i + 1 < walk.size(); ++i) {
				const Circle& circle = circleAt(i);
				if (circle.radius <= 0.0) {
					appendTaut<Surface>(out, surface.rounded(circle.center));
					continue;
				}
				eachArcSpot(i, [&](const Spot& spot) { appendTaut<Surface>(out, surface.rounded(spot)); });
			}
			appendTaut<Surface>(out, goal);
		}

	  private:
		static constexpr std::int32_t kStart = 0;
		static constexpr std::int32_t kGoal = 1;
		static constexpr int		  kMostInsertions = 3;
		static constexpr double		  kSlackMm = 0.5; // a leg this much too near a corner is let be

		// An arc's points are 26 degrees apart, the last two up to 26.6, so its chords are 2.7% of the radius inside it.
		static constexpr double kArcCosine = 0.8987940462991670;
		static constexpr double kArcSine = 0.4383711467890774;
		static constexpr double kLongestChord = 0.46; // over the radius
		static constexpr int	kMostArcSteps = 13;	  // the whole way round

		// Round a vertex of the mesh, or an end of the walk.
		struct Circle {
			Spot		  center;
			double		  radius = 0.0; // 0 at a vertex a disc needn't keep clear of
			double		  side = 0.0;	// 1 kept on the left, -1 on the right, 0 not known yet
			std::uint32_t vertex = 0;
			int			  insertions = 0;
			bool		  isMeasured = false;
			bool		  isSwept = false; // halfTurns is counted
			int			  halfTurns = 0;
		};

		// A circle of the walk, and the leg from it to the next.
		struct Stop {
			std::int32_t		  circle;
			bool				  isJoined = false;
			bool				  isChecked = false;
			typename Surface::Leg leg{};
		};

		// An edge out of the corridor, and the triangle past it.
		struct SideEdge {
			std::int32_t across;
			Spot		 from;
			Spot		 to;
		};

		// An edge of the corridor that the walk can't cross, and the side it has that on, as a circle has.
		struct BlockedSide {
			std::array<std::uint32_t, 2> vertices;
			typename Surface::Leg		 line;
			double						 side;
		};

		// The spots a walk bends at round a stop's circle.
		template <typename OnSpot> void eachArcSpot(std::size_t stop, OnSpot&& onSpot) {
			const Circle& circle = circleAt(stop);
			const Spot&	  leaving = walk[stop].leg.from;
			Spot		  spot = walk[stop - 1].leg.to;
			onSpot(spot);
			for (int step = 0; step < kMostArcSteps && surface.distance(spot, leaving) > circle.radius * kLongestChord; ++step) {
				spot = surface.turned(circle.center, spot, kArcCosine, circle.side * kArcSine);
				onSpot(spot);
			}
			onSpot(leaving);
		}

		Circle&		  circleAt(std::size_t stop) { return circles[static_cast<std::size_t>(walk[stop].circle)]; }
		Spot		  vertexSpot(std::int32_t triangle, int i) const { return surface.spot(mesh.vertex(mesh.triangle(triangle).v[i])); }
		std::uint32_t vertexOf(std::int32_t triangle, int i) const { return mesh.triangle(triangle).v[i]; }

		// The edge of the corridor's triangle `step` that the walk leaves by, or -1 in its last.
		int exitOf(std::size_t step) const {
			return step + 1 < corridor.size() ? sharedEdgeIndex(mesh.triangle(corridor[step] / 4), corridor[step + 1] / 4) : -1;
		}

		bool isCrossed(std::int32_t triangle) {
			touched.add(triangle);
			return traversable(mesh, triangle, belief);
		}

		std::int32_t addCorner(std::int32_t triangle, int i) {
			const std::uint32_t vertex = vertexOf(triangle, i);
			if (const std::int32_t* known = circleOf.find(vertex)) {
				return *known;
			}
			Circle circle{vertexSpot(triangle, i)};
			circle.vertex = vertex;
			const auto readFan = [&] {
				corridor::anyAroundVertex(mesh, triangle, vertex, [&](std::int32_t around) {
					touched.add(around);
					return false;
				});
			};
			if (radius > 0.0 && answers.at(mesh, stars, triangle, i, belief, readFan)) {
				// An end nearer than the radius is let be, and the walk comes no nearer than it.
				const double away = std::min(
					surface.distance(circle.center, circles[kStart].center), surface.distance(circle.center, circles[kGoal].center)
				);
				circle.radius = away > kSlackMm ? std::min(radius, away) : 0.0;
			}
			const auto at = static_cast<std::int32_t>(circles.size());
			circles.push_back(circle);
			circleOf.insert(vertex, at);
			return at;
		}

		void readCorridor() {
			for (std::size_t step = 0; step < corridor.size(); ++step) {
				const std::int32_t triangle = corridor[step] / 4;
				const int		   entry = corridor[step] % 4;
				const int		   leaving = exitOf(step);
				for (int i = 0; i < 3; ++i) {
					Circle& circle = circles[static_cast<std::size_t>(addCorner(triangle, i))];
					if (leaving >= 0 && circle.side == 0.0 && i != (leaving + 2) % 3) {
						circle.side = i == leaving ? -1.0 : 1.0;
					}
				}
				for (int e = 0; e < 3 && radius > 0.0; ++e) {
					const std::int32_t across = mesh.triangle(triangle).neighbor[e];
					if (e == entry || e == leaving) {
						continue;
					}
					const Spot from = vertexSpot(triangle, e);
					const Spot to = vertexSpot(triangle, (e + 1) % 3);
					if (across >= 0 && isCrossed(across)) {
						sideEdges.push_back({across, from, to});
						continue;
					}
					// In an end's triangle one corner is on neither side yet.
					const std::array<std::uint32_t, 2> vertices{vertexOf(triangle, e), vertexOf(triangle, (e + 1) % 3)};
					const double					   first = circles[static_cast<std::size_t>(*circleOf.find(vertices[0]))].side;
					const double					   last = circles[static_cast<std::size_t>(*circleOf.find(vertices[1]))].side;
					blockedSides.push_back({vertices, surface.legBetween(from, 0.0, to, 0.0), first != 0.0 ? first : last});
				}
			}
		}

		void tighten() {
			do {
				settle(0);
				for (std::size_t at = 0; at + 1 < walk.size();) {
					if (walk[at].isChecked) {
						++at;
					} else if (putInWorst(at)) {
						settle(at);
						at = 0;
					} else {
						walk[at].isChecked = true;
					}
				}
			} while (shrinkOverWalls());
		}

		// Shrinks the circles that the walk goes round past a blocked edge, to half the way to it. Whether any did.
		bool shrinkOverWalls() {
			bool isAnySmaller = false;
			for (std::size_t stop = 1; stop + 1 < walk.size(); ++stop) {
				Circle& circle = circleAt(stop);
				double	most = circle.radius;
				for (const std::vector<BlockedSide>* sides : {&blockedSides, &blockedBeside}) {
					for (const BlockedSide& wall : *sides) {
						const double half = distanceTo(wall.line, circle.center) * 0.5;
						if (wall.vertices[0] == circle.vertex || wall.vertices[1] == circle.vertex || half >= most) {
							continue;
						}
						eachArcSpot(stop, [&](const Spot& spot) { most = isBetween(wall.line, circle.center, spot) ? half : most; });
					}
				}
				if (most < circle.radius) {
					circle.radius = most > kSlackMm ? most : 0.0;
					unjoinFrom(walk[stop].circle);
					isAnySmaller = true;
				}
			}
			return isAnySmaller;
		}

		bool isBetween(const typename Surface::Leg& wall, const Spot& from, const Spot& to) const {
			const auto first = surface.beside(wall, from);
			const auto last = surface.beside(wall, to);
			if (first.left * last.left >= 0.0) {
				return false;
			}
			const typename Surface::Leg way = surface.legBetween(from, 0.0, to, 0.0);
			return surface.beside(way, wall.from).left * surface.beside(way, wall.to).left < 0.0;
		}

		// Shrinks a circle to half the way from its corner to what is across the corridor from it.
		void measure(std::int32_t at, double side) {
			Circle& circle = circles[static_cast<std::size_t>(at)];
			circle.side = side;
			if (circle.isMeasured || circle.radius <= 0.0) {
				return;
			}
			circle.isMeasured = true;
			for (const BlockedSide& other : blockedSides) {
				if (other.side * side <= 0.0 && other.vertices[0] != circle.vertex && other.vertices[1] != circle.vertex) {
					circle.radius = std::min(circle.radius, distanceTo(other.line, circle.center) * 0.5);
				}
			}
			auto blocked = [&](std::int32_t triangle) { return !isCrossed(triangle); };
			for (std::size_t step = 1; step + 1 < corridor.size(); ++step) {
				const std::int32_t triangle = corridor[step] / 4;
				const NavTriangle& face = mesh.triangle(triangle);
				const int		   apex = apexVertexOfEdgePair(corridor[step] % 4, exitOf(step));
				if (face.v[apex] != circle.vertex || (face.faceBlocker <= 0 && face.edgePairWallWidthMm[apex] >= diameterMm)) {
					continue;
				}
				Touched visited;
				auto	firstVisit = [&](std::int32_t other) {
					   const bool isFirst = !visited.has(other);
					   visited.add(other);
					   return isFirst;
				};
				const std::int64_t width = corridor::widthAt(mesh, blocked, firstVisit, triangle, apex, diameterMm).mm;
				if (width < diameterMm) {
					circle.radius = std::min(circle.radius, static_cast<double>(width) * 0.5);
				}
			}
		}

		double distanceTo(const typename Surface::Leg& leg, const Spot& spot) const {
			const auto place = surface.beside(leg, spot);
			if (place.along < 0.0) {
				return surface.distance(spot, leg.from);
			}
			return place.beyond > 0.0 ? surface.distance(spot, leg.to) : std::abs(place.left);
		}

		void unjoinFrom(std::int32_t circle) {
			for (std::size_t stop = 0; stop < walk.size(); ++stop) {
				if (walk[stop].circle == circle || (stop + 1 < walk.size() && walk[stop + 1].circle == circle)) {
					unjoin(stop);
				}
			}
		}

		void unjoin(std::size_t stop) {
			walk[stop].isJoined = false;
			walk[stop].isChecked = false;
		}

		void remove(std::size_t stop) {
			walk.erase(walk.begin() + static_cast<std::ptrdiff_t>(stop));
			unjoin(stop - 1);
		}

		// Whether the corridor goes more than half way round a corner on its way from the start to the goal.
		bool goesRound(Circle& circle) const {
			if (!circle.isSwept) {
				circle.isSwept = true;
				// The whole half turns to the left so far, by the corridor's middle.
				const Spot& first = circles[kStart].center;
				Spot		from = first;
				bool		wasLeft = true;
				for (std::size_t step = 0; step < corridor.size(); ++step) {
					const int  leaving = exitOf(step);
					const Spot to = leaving < 0 ? circles[kGoal].center
												: (vertexSpot(corridor[step] / 4, leaving) + vertexSpot(corridor[step] / 4, (leaving + 1) % 3)) * 0.5;
					const bool isLeft = surface.lean(circle.center, first, to) >= 0.0;
					if (isLeft != wasLeft) {
						circle.halfTurns += surface.lean(circle.center, from, to) >= 0.0 ? 1 : -1;
					}
					from = to;
					wasLeft = isLeft;
				}
			}
			return circle.side > 0.0 ? circle.halfTurns >= 1 : circle.halfTurns <= -2;
		}

		// Whether the walk bends at this stop away from the side its circle is on. A bend of more than half a turn, round the end
		// of a wall, looks like one of less the other way.
		bool bendsWrong(std::size_t stop) {
			Circle&		  circle = circleAt(stop);
			const Spot&	  arriving = walk[stop - 1].leg.to;
			const Spot&	  leaving = walk[stop].leg.from;
			if (circle.radius <= 0.0) {
				return circle.side * surface.beside(walk[stop - 1].leg, walk[stop].leg.to).left < 0.0;
			}
			const bool isShort = surface.distance(arriving, leaving) < circle.radius * std::numbers::sqrt2;
			if (circle.side * surface.lean(circle.center, arriving, leaving) < 0.0) {
				return isShort || !goesRound(circle);
			}
			if (isShort || walk[stop - 1].circle == walk[stop + 1].circle || goesRound(circle)) {
				return false;
			}
			const Circle& before = circleAt(stop - 1);
			const Circle& after = circleAt(stop + 1);
			const auto	  past = surface.legBetween(before.center, before.side * before.radius, after.center, after.side * after.radius);
			return circle.side * surface.beside(past, circle.center).left >= circle.radius;
		}

		// Joins the walk's circles by legs from stop `at` on, and drops those it bends round the wrong way.
		void settle(std::size_t at) {
			while (at + 1 < walk.size()) {
				Circle& circle = circleAt(at);
				Circle& next = circleAt(at + 1);
				if (!walk[at].isJoined) {
					const double gap = surface.distance(circle.center, next.center);
					const bool	 isAcross = circle.side * next.side < 0.0 && circle.radius > 0.0 && next.radius > 0.0;
					if (isAcross && circle.radius + next.radius > gap) {
						circle.radius = std::min(circle.radius, gap * 0.5);
						next.radius = std::min(next.radius, gap * 0.5);
						unjoinFrom(walk[at].circle);
						unjoinFrom(walk[at + 1].circle);
						at = 0;
						continue;
					}
					// One circle inside the other: the walk goes round the outer one. An end is on a circle at the most.
					const bool isFromStart = at == 0;
					const bool isToGoal = at + 2 == walk.size();
					const bool isEnd = isFromStart || isToGoal;
					if (isEnd ? gap <= 0.0 : !isAcross && std::abs(circle.radius - next.radius) >= gap) {
						remove(isToGoal || (!isFromStart && circle.radius < next.radius) ? at : at + 1);
						at -= at > 0 ? 1 : 0;
						continue;
					}
					walk[at].leg = surface.legBetween(circle.center, circle.side * circle.radius, next.center, next.side * next.radius);
					walk[at].isJoined = true;
				}
				if (at > 0 && bendsWrong(at)) {
					remove(at);
					--at;
					continue;
				}
				++at;
			}
		}

		// How much nearer to a circle's corner than its radius the leg from a stop comes, and the side it has that corner on.
		std::pair<double, double> cutInto(const Circle& circle, const typename Surface::Leg& leg) const {
			const auto	 place = surface.beside(leg, circle.center);
			const double side = circle.side != 0.0 ? circle.side : (place.left < 0.0 ? -1.0 : 1.0);
			double		 away = side * place.left;
			if (std::abs(away) >= radius) {
				return {0.0, side};
			}
			if (place.along < 0.0) {
				away = surface.distance(circle.center, leg.from);
			} else if (place.beyond > 0.0) {
				away = surface.distance(circle.center, leg.to);
			}
			return {circle.radius - away, side};
		}

		// Puts the corner that the leg from a stop cuts deepest into in after it. False if it cuts into none.
		bool putInWorst(std::size_t stop) {
			const typename Surface::Leg leg = walk[stop].leg;
			addCornersNear(leg);
			std::int32_t worst = -1;
			double		 most = kSlackMm;
			double		 side = 0.0;
			for (std::int32_t at = kGoal + 1; at < static_cast<std::int32_t>(circles.size()); ++at) {
				const Circle& circle = circles[static_cast<std::size_t>(at)];
				if (at == walk[stop].circle || at == walk[stop + 1].circle || circle.insertions == kMostInsertions) {
					continue;
				}
				const auto [cut, onSide] = cutInto(circle, leg);
				if (cut <= most) {
					continue;
				}
				// Where the walk goes round a circle that a vertex of open ground is inside, it needn't keep to its side of that.
				if (circle.radius <= 0.0 && std::ranges::any_of(walk, [&](const Stop& other) {
						const Circle& around = circles[static_cast<std::size_t>(other.circle)];
						return around.radius > 0.0 && surface.distance(around.center, circle.center) <= around.radius;
					})) {
					continue;
				}
				measure(at, onSide);
				if (const double measured = cutInto(circle, leg).first; measured > most) {
					worst = at;
					most = measured;
					side = onSide;
				}
			}
			if (worst < 0) {
				return false;
			}
			Circle& circle = circles[static_cast<std::size_t>(worst)];
			++circle.insertions;
			unjoin(stop);
			// Past an end of the leg, it is in the way of the circle there: one on the same side bulges out less than it does.
			const auto place = surface.beside(leg, circle.center);
			if (place.beyond > 0.0 && circleAt(stop + 1).side == side) {
				walk[stop + 1] = Stop{worst};
			} else if (place.along < 0.0 && circleAt(stop).side == side) {
				walk[stop] = Stop{worst};
				unjoin(stop - 1);
			} else {
				walk.insert(walk.begin() + static_cast<std::ptrdiff_t>(stop) + 1, Stop{worst});
			}
			return true;
		}

		// The corners out of the corridor by a leg: those of the triangles reached over edges within the radius of it.
		void addCornersNear(const typename Surface::Leg& leg) {
			const auto isNear = [&](const Spot& from, const Spot& to) {
				const auto first = surface.beside(leg, from);
				const auto last = surface.beside(leg, to);
				return std::min(first.left, last.left) < radius && std::max(first.left, last.left) > -radius &&
					   std::max(first.along, last.along) > -radius && std::min(first.beyond, last.beyond) < radius;
			};
			Touched near;
			for (const SideEdge& edge : sideEdges) {
				if (isNear(edge.from, edge.to)) {
					near.add(edge.across);
				}
			}
			for (std::size_t head = 0; head < near.ids.size(); ++head) {
				const std::int32_t triangle = near.ids[head];
				const bool		   isNew = !readBeside.has(triangle);
				readBeside.add(triangle);
				for (int i = 0; i < 3; ++i) {
					addCorner(triangle, i);
					const std::int32_t across = mesh.triangle(triangle).neighbor[i];
					const Spot		   from = vertexSpot(triangle, i);
					const Spot		   to = vertexSpot(triangle, (i + 1) % 3);
					if (across >= 0 && isCrossed(across)) {
						if (!near.has(across) && isNear(from, to)) {
							near.add(across);
						}
					} else if (isNew) {
						blockedBeside.push_back({{vertexOf(triangle, i), vertexOf(triangle, (i + 1) % 3)}, surface.legBetween(from, 0.0, to, 0.0), 0.0});
					}
				}
			}
		}

		const Surface&				  surface;
		const View&					  mesh;
		const SearchBelief&			  belief;
		std::int64_t				  diameterMm;
		double						  radius;
		std::span<const std::int32_t> corridor;
		StarMemo&					  stars;
		CornerAnswers&				  answers;
		Touched&					  touched;

		std::vector<Circle>										circles;  // the walk's ends, then each corner once
		IncrementalHashMap<std::uint32_t, std::int32_t, IdHash> circleOf; // by vertex
		std::vector<SideEdge>									sideEdges;
		std::vector<BlockedSide>								blockedSides;
		std::vector<BlockedSide>								blockedBeside; // out of the corridor, by the legs looked at
		Touched													readBeside;	   // the triangles those are of
		std::vector<Stop>										walk;
	};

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
	// Corridors that bend at different corners can each be the better one, depending on the
	// portals still to come, so a state keeps every corridor but those that another is no longer
	// than, to every point of the portal they share. A label popped in a goal's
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

		Sweep(
			const Surface&		surface,
			const View&			mesh,
			Ends<Point>			endsIn,
			std::int64_t		agentRadiusMm,
			const SearchBelief& beliefIn,
			Touched&			touchedIn,
			CorridorWork&		workIn
		)
			: surface(surface),
			  ends(std::move(endsIn)),
			  belief(beliefIn),
			  touched(touchedIn),
			  corridorWork(workIn) {
			diameterMm = discDiameterMm(agentRadiusMm);
			radiusMm   = agentRadiusMm;
			radius	   = static_cast<double>(agentRadiusMm);
			startSpot  = surface.spot(ends.start);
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
			newestAt.insert(startState, 0);
			open.push({first.best, nearest(startSpot), tieOf(mesh, mesh.triangle(ends.startTri), ends.start, ends.start, startSpot), 0});
			peakOpenSet = static_cast<std::int64_t>(open.size());
		}

		// Work until `budget` units are spent (kWorkPerExpansion has what is charged) or `expansionCap`
		// labels are closed, then Running. The budget is looked at before each pop, so a step goes past
		// it by what its last label takes and no more: tried at its exact walk to a goal, expanded, or both.
		// Past it a goal whose walk is known is still accepted, for one more pull of its corridor
		// (`answer`). At the cap a pop that expands nothing is still made. The same labels pop in the same order however the
		// work is sliced.
		SearchProgress step(const View& mesh, StarMemo& stars, BeliefClearance& clearance, std::int64_t budget, std::int64_t expansionCap);

		// The answer's walk (Found): its points into `out`, and the length the search accepted it at.
		double answer(const View& mesh, StarMemo& stars, std::vector<Point>& out);
		std::int32_t answerGoal() const { return labels[static_cast<std::size_t>(goalLabel)].goal; }

		std::int64_t nodesExpanded = 0; // labels popped and closed (each expanded once)
		std::int64_t peakOpenSet   = 0;
		bool		 isCapped = false; // stopped at `expansionCap`

		static constexpr int kStartEntry = 3;
		static std::int32_t	 stateId(std::int32_t tri, int entry) { return tri * 4 + entry; }

	  private:
		// Where the last string-pull bent: at an end of the portal of a label.
		struct Bend {
			std::int32_t label;
			bool		 isLeft;
		};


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

		void   replaySince(std::int32_t from, std::int32_t li, const Portal<Spot>& step);
		void   advance(std::int32_t li, Funnel<Spot>& funnel, const Portal<Spot>& step);
		void   findStretches(const Funnel<Spot>& funnel, std::int32_t li, const Portal<Spot>& entry);
		double pullCorridor(std::int32_t li, std::int32_t goal);

		Surface				 surface;
		Ends<Point>			 ends;
		const SearchBelief&	 belief;
		Touched&			 touched;
		CorridorWork&		 corridorWork;
		std::int64_t		 diameterMm	  = 0;
		std::int64_t		 radiusMm	  = 0;
		double				 radius		  = 0.0;
		Spot				 startSpot{};
		std::vector<Spot>	 goalSpots;
		bool				 goalsShareTriangle = true;
		std::int32_t		 goalLabel			= -1;

		LabelPages<Spot>												 labels;
		std::priority_queue<Node, std::vector<Node>, NodeWorse>			 open;
		IncrementalHashMap<std::int32_t, std::int32_t, IdHash>			 newestAt; // by state, the first of its labels
		CornerAnswers										   corners;
		std::vector<Portal<Spot>>							   replay;
		StretchPages<Spot>												 kept;	 // the stretches of the labels that have been compared
		std::vector<Stretch<Spot>>										 found;	 // by findStretches
		std::vector<Bend>									   bends; // of the last corridor pulled to a goal
	};

	// The portals of label li's corridor after the one of label `from`, and then `step`, into `replay`.
	template <typename View>
	void Sweep<View>::replaySince(std::int32_t from, std::int32_t li, const Portal<Spot>& step) {
		replay.clear();
		for (std::int32_t at = li; at > 0 && at != from; at = labels[static_cast<std::size_t>(at)].cameFrom) {
			replay.push_back(labels[static_cast<std::size_t>(at)].entry);
		}
		std::reverse(replay.begin(), replay.end());
		replay.push_back(step);
	}

	// Pull one more portal into the funnel of label li's corridor. Where the path bends at a
	// bound, the pull resumes with every portal since the one the bound came from, found back
	// along the corridor's labels, so the funnel is always the corridor's own: its length is the
	// true one to its apex, and its cone the part of the portal the apex sees.
	template <typename View>
	void Sweep<View>::advance(std::int32_t li, Funnel<Spot>& funnel, const Portal<Spot>& step) {
		if (narrow(surface, funnel, step)) {
			return;
		}
		// The bound the string-pull bends at: the left one when the step's right end
		// crosses it; else the right one, which is the step's own right end when that end
		// tightened the cone before the left end crossed it.
		const bool		   rightTightens	= surface.turn(funnel.apex, funnel.right, step.right) <= 0.0;
		const bool		   rightCrossesLeft = rightTightens && crossesLeft(surface, funnel, step.right);
		const Spot		   bound			= rightCrossesLeft ? funnel.left : (rightTightens ? step.right : funnel.right);
		const std::int32_t from = rightCrossesLeft ? funnel.leftFrom : (rightTightens ? step.label : funnel.rightFrom);
		funnel.length += surface.distance(funnel.apex, bound);
		funnel.apex		 = bound;
		funnel.left		 = bound;
		funnel.right = bound;
		funnel.leftFrom	 = from;
		funnel.rightFrom = from;
		if (from != step.label) { // else no portal comes after the bound's
			replaySince(from, li, step);
			corridorWork.portals += pull(surface, funnel, replay, [](const Funnel<Spot>&, bool) {});
		}
	}

	// The stretches of `entry` for the corridor with this funnel, which came from label li, into
	// `found`: the part the apex sees, and on either side the parts past a bound, each
	// seen from one of the corners the walk to that end of the portal bends at.
	template <typename View>
	void Sweep<View>::findStretches(const Funnel<Spot>& funnel, std::int32_t li, const Portal<Spot>& entry) {
		found.clear();
		const auto bendsTo = [&](const Spot& bound, std::int32_t from, const Spot& target) {
			Funnel<Spot> past = funnelAt(bound, from);
			past.length = funnel.length + surface.distance(funnel.apex, bound);
			found.push_back({past.apex, past.length, 1.0});
			replaySince(from, li, entry);
			replay.push_back({target, target, -1});
			corridorWork.portals +=
				pull(surface, past, replay, [&](const Funnel<Spot>& bent, bool) { found.push_back({bent.apex, bent.length, 1.0}); });
		};
		if (!surface.same(funnel.left, funnel.apex) && surface.lean(funnel.apex, funnel.left, entry.left) < 0.0) {
			bendsTo(funnel.left, funnel.leftFrom, entry.left);
			std::reverse(found.begin(), found.end());
		}
		const std::size_t middle = found.size();
		found.push_back({funnel.apex, funnel.length, 1.0});
		if (!surface.same(funnel.right, funnel.apex) && surface.lean(funnel.apex, funnel.right, entry.right) > 0.0) {
			bendsTo(funnel.right, funnel.rightFrom, entry.right);
		}
		// Two neighbours part where the line from the one nearer the apex through the other meets the portal.
		double reached = 0.0;
		for (std::size_t at = 0; at + 1 < found.size(); ++at) {
			const bool	 isLeft = at < middle;
			const Spot&	 inner = found[isLeft ? at + 1 : at].corner;
			const Spot&	 outer = found[isLeft ? at : at + 1].corner;
			const double atLeft = surface.lean(inner, outer, entry.left);
			const double atRight = surface.lean(inner, outer, entry.right);
			reached = std::clamp(atLeft != atRight ? atLeft / (atLeft - atRight) : reached, reached, 1.0);
			found[at].end = reached;
		}
	}

	// The string-pull of label li's corridor to goal `goal`, every portal from the start:
	// its bends into `bends`, and its length.
	template <typename View>
	double Sweep<View>::pullCorridor(std::int32_t li, std::int32_t goal) {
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
		bends.clear();
		Funnel<Spot> taut = funnelAt(startSpot, -1);
		corridorWork.portals += pull(surface, taut, replay, [&](const Funnel<Spot>& bent, bool isLeft) {
			if (bent.leftFrom >= 0) { // else at an end of the walk
				bends.push_back({bent.leftFrom, isLeft});
			}
		});
		return lengthTo(surface, taut, goalSpot);
	}

	template <typename View>
	double Sweep<View>::answer(const View& mesh, StarMemo& stars, std::vector<Point>& out) {
		const std::int32_t goal = answerGoal();
		const double	   length = pullCorridor(goalLabel, goal);
		std::vector<std::int32_t>								states; // from the goal's triangle
		IncrementalHashMap<std::int32_t, std::int32_t, IdHash> lastIn; // the last of them in a triangle, on the way from the start
		for (std::int32_t at = goalLabel; at >= 0; at = labels[static_cast<std::size_t>(at)].cameFrom) {
			const std::int32_t state = labels[static_cast<std::size_t>(at)].state;
			if (lastIn.find(state / 4) == nullptr) {
				lastIn.insert(state / 4, static_cast<std::int32_t>(states.size()));
			}
			states.push_back(state);
		}
		// The corridor, less any way out and back to the same triangle.
		std::vector<std::int32_t> corridor;
		for (auto at = static_cast<std::int32_t>(states.size()) - 1; at >= 0;) {
			corridor.push_back(states[static_cast<std::size_t>(at)]);
			at = *lastIn.find(corridor.back() / 4) - 1;
		}
		std::vector<VertexBend> rounded;
		for (const Bend& bend : bends) {
			// The triangle a portal leads into has the portal's right end first.
			const std::int32_t state = labels[static_cast<std::size_t>(bend.label)].state;
			rounded.push_back({mesh.triangle(state / 4).v[(state % 4 + (bend.isLeft ? 1 : 0)) % 3], bend.isLeft});
		}
		DiscWalk<View>(surface, mesh, belief, radiusMm, corridor, stars, corners, touched)
			.write(ends.start, ends.goals[static_cast<std::size_t>(goal)], rounded, out);
		return length;
	}

	template <typename View>
	SearchProgress Sweep<View>::step(const View& mesh, StarMemo& stars, BeliefClearance& clearance, std::int64_t budget, std::int64_t expansionCap) {
		const auto spent = [&] {
			return nodesExpanded * kWorkPerExpansion + clearance.work() + corridorWork.work();
		};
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
			isCapped = nodesExpanded >= expansionCap && !expandsNothing(labels[static_cast<std::size_t>(li)], ti);
			if (isCapped || (spent() - before >= budget && !labels[static_cast<std::size_t>(li)].exact)) {
				return SearchProgress::Running;
			}
			open.pop();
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
						const double walk = pullCorridor(li, static_cast<std::int32_t>(k));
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
				std::int32_t*	   newest = newestAt.find(ns);
				const std::int32_t label = static_cast<std::int32_t>(labels.size());
				// A state is entered through one portal, so a corridor it holds has worked it out.
				Portal<Spot> step;
				if (newest != nullptr) {
					step = labels[static_cast<std::size_t>(*newest)].entry;
				} else {
					const PortalSpan<Spot> span = portalSpan(surface, mesh, ti, e, radius, cornerAt);
					step						= {span.left, span.right, label};
				}
				step.label = label;
				Funnel<Spot>		   next = funnel;
				advance(li, next, step);
				// Width gate (walls): the same squeeze measured against what this belief
				// blocks, walls included, where the stored width admits the disc, since it is
				// never wider. Skipped for the start state like the stored gate, so a walker
				// already standing in a gap can leave his triangle. Asked only of a step
				// that no corridor the state holds beats.
				auto passes = [&] { return apex < 0 || clearance.admits(mesh, ti, apex, diameterMm, radiusMm, belief, touched); };
				const double score = this->score(next, step);
				if (newest != nullptr) {
					// The first corridor of a state is left without its stretches until a second comes.
					Label<Spot>& other = labels[static_cast<std::size_t>(*newest)];
					if (other.stretches.empty()) {
						findStretches(other.funnel, other.cameFrom, other.entry);
						other.stretches = kept.keep(found);
					}
					findStretches(next, li, step);
				}
				const auto beats = [&](std::span<const Stretch<Spot>> one, std::span<const Stretch<Spot>> other) {
					return noLonger(surface, step, one, other, corridorWork.stretches);
				};
				bool beaten = false;
				for (std::int32_t id = newest != nullptr ? *newest : -1; id >= 0 && !beaten;
					 id = labels[static_cast<std::size_t>(id)].next) {
					const Label<Spot>& other = labels[static_cast<std::size_t>(id)];
					// A goal label pulled exactly is known by its walk: it beats only a corridor
					// whose own bound is no better.
					beaten = other.exact ? score >= other.best : beats(other.stretches, found);
				}
				if (beaten || !passes()) {
					continue;
				}
				// Those still to be expanded that this one beats go.
				for (std::int32_t* at = newest; at != nullptr && *at >= 0;) {
					Label<Spot>& other = labels[static_cast<std::size_t>(*at)];
					if (!other.closed && !other.exact && beats(found, other.stretches)) {
						other.closed = true;
						*at = other.next;
					} else {
						at = &other.next;
					}
				}
				Label<Spot> fresh;
				fresh.funnel   = next;
				fresh.entry	   = step;
				fresh.best	   = score;
				fresh.state	   = ns;
				fresh.cameFrom = li;
				if (newest != nullptr) {
					fresh.stretches = kept.keep(found);
					fresh.next = std::exchange(*newest, label);
				} else {
					newestAt.insert(ns, label);
				}
				labels.push_back(fresh);
				open.push(
					{score,
					 nearest(Spot((step.left + step.right) * 0.5)),
					 tieOf(mesh, mesh.triangle(nb), mesh.vertex(tri.v[e]), mesh.vertex(tri.v[(e + 1) % 3]), next.apex),
					 label}
				);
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
		const std::int32_t		tri = standOn(mesh, surface.locate(mesh, p), p, belief, [](std::int32_t) {});
		return tri >= 0 && traversable(mesh, tri, belief) ? tri : -1;
	}

	template <typename View>
	typename PathSearch<View>::Result pathOver(
		const View&					view,
		const typename View::Point& start,
		const typename View::Point& goal,
		std::int64_t				agentRadiusMm,
		const BeliefFilter&			belief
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
			const std::int32_t		startTri = standOn(view, surface.locate(view, start), start, held, ignore);
			const std::int32_t		goalTri	 = standOn(view, surface.locate(view, goal), goal, held, ignore);
			if (startTri >= 0 && goalTri >= 0 && startTri != goalTri && traversable(view, startTri, held) && traversable(view, goalTri, held) &&
				!components->sameComponent(startTri, goalTri)) {
				return {};
			}
		}
		PathSearch<View> search({start, {goal}, agentRadiusMm, std::move(held), 0});
		search.step(view, kRunToEnd);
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
		search::CorridorWork	corridorWork;
		// Work units charged to step's callers. A step is charged at most its grant and one
		// expansion; what it did past that is charged to the steps after it, if there are any.
		std::int64_t billed = 0;
		// What the search measures on.
		std::optional<Surface> surface;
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

		search::Ends<Point> forwardEnds() const {
			search::Ends<Point> ends{args.start, startTri, {}, goalTris};
			for (const std::int32_t g : liveGoals) {
				ends.goals.push_back(args.goals[static_cast<std::size_t>(g)]);
			}
			return ends;
		}

		void begin(const View& mesh) {
			begun					   = true;
			const SearchBelief& belief = args.belief;
			auto				touch  = [&](std::int32_t t) { touched.add(t); };
			surface.emplace(mesh, args.start);
			// An end on a face this belief cannot cross (a start inside a wall the agent knows
			// blocks) has no path: without this, A* could exit a blocked start through a floor
			// neighbor and "escape" a wall.
			startTri = search::standOn(mesh, surface->locate(mesh, args.start), args.start, belief, touch);
			for (std::size_t g = 0; g < args.goals.size(); ++g) {
				const std::int32_t tri = search::standOn(mesh, surface->locate(mesh, args.goals[g]), args.goals[g], belief, touch);
				if (tri >= 0 && search::traversable(mesh, tri, belief)) {
					liveGoals.push_back(static_cast<std::int32_t>(g));
					goalTris.push_back(tri);
				}
			}
			if (startTri < 0 || !search::traversable(mesh, startTri, belief) || liveGoals.empty()) {
				progress = SearchProgress::Exhausted;
				return;
			}
			if (liveGoals.size() == 1 && goalTris[0] == startTri) {
				const Point& to	 = args.goals[static_cast<std::size_t>(liveGoals[0])];
				progress		 = SearchProgress::Found;
				goal			 = liveGoals[0];
				answer.reachable = true;
				answer.points	 = {args.start, to};
				if (args.agentRadiusMm > 0 && args.start != to) {
					const std::array<std::int32_t, 1> corridor{Sweep::stateId(startTri, Sweep::kStartEntry)};
					search::CornerAnswers			  corners;
					search::DiscWalk<View>(*surface, mesh, belief, args.agentRadiusMm, corridor, stars, corners, touched)
						.write(args.start, to, {}, answer.points);
				}
				answer.cost		 = surface->distance(surface->spot(args.start), surface->spot(to));
				return;
			}
			if (liveGoals.size() == 1 && args.goalSidePhase > 0) {
				search::Ends<Point> back{args.goals[static_cast<std::size_t>(liveGoals[0])], goalTris[0], {args.start}, {startTri}};
				phase = std::make_unique<Sweep>(*surface, mesh, std::move(back), args.agentRadiusMm, belief, touched, corridorWork);
			} else {
				forward = std::make_unique<Sweep>(*surface, mesh, forwardEnds(), args.agentRadiusMm, belief, touched, corridorWork);
			}
		}

		std::int64_t done() const { return expanded() * kWorkPerExpansion + clearance.work() + corridorWork.work(); }

		void bill(std::int64_t grant) { billed = std::min(done(), billed + grant + kWorkPerExpansion); }

		void count(Result& result) const {
			result.work				 = static_cast<std::uint32_t>(billed / kWorkPerExpansion);
			result.clearanceSearches = clearance.searches;
			result.clearanceReads = clearance.reads;
			result.clearanceLookups = clearance.lookups;
			result.portalsPulled = corridorWork.portals;
			result.stretchesCompared = corridorWork.stretches;
		}

		void finish(const View& mesh, Sweep& sweep, SearchProgress how, bool fromGoal) {
			answer.nodesExpanded = phaseExpanded + sweep.nodesExpanded;
			answer.peakOpenSet	 = std::max(phasePeak, sweep.peakOpenSet);
			progress			 = how;
			if (how == SearchProgress::Found) {
				answer.cost		 = sweep.answer(mesh, stars, answer.points);
				answer.reachable = true;
				if (fromGoal) {
					std::reverse(answer.points.begin(), answer.points.end());
					goal = liveGoals[0];
				} else {
					goal = liveGoals[static_cast<std::size_t>(sweep.answerGoal())];
				}
			}
			phase.reset();
			forward.reset();
		}

		SearchProgress step(const View& mesh, std::uint32_t n) {
			if (progress != SearchProgress::Running) {
				return progress;
			}
			assert(mesh.widthsCurrent() && "SearchState: corridor widths lag behind a patch");
			if (!mesh.widthsCurrent()) {
				return progress; // stale widths could route a disc through a gap it does not fit
			}
			if (!begun) {
				begin(mesh);
				if (progress != SearchProgress::Running) {
					count(answer);
					return progress;
				}
			}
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
					finish(mesh, *phase, how, true);
					bill(grant);
					count(answer);
					return progress;
				}
				left -= std::min(left, done() - before);
				if (!phase->isCapped) {
					bill(grant);
					return progress;
				}
				phaseExpanded = phase->nodesExpanded;
				phasePeak	  = phase->peakOpenSet;
				phase.reset();
				forward = std::make_unique<Sweep>(*surface, mesh, forwardEnds(), args.agentRadiusMm, args.belief, touched, corridorWork);
			}
			const SearchProgress how = forward->step(mesh, stars, clearance, left, std::numeric_limits<std::int64_t>::max());
			if (how != SearchProgress::Running) {
				finish(mesh, *forward, how, false);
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
		Result soFar;
		soFar.nodesExpanded = impl->expanded();
		impl->count(soFar);
		soFar.peakOpenSet = std::max({impl->phasePeak, impl->phase != nullptr ? impl->phase->peakOpenSet : 0, impl->forward != nullptr ? impl->forward->peakOpenSet : 0});
		return soFar;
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
