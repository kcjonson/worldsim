#include "PathQuery.h"

#include "../core/IncrementalHashMap.h"
#include "../core/Vec2i64.h"
#include "../predicates/Predicates.h"
#include "CorridorWidth.h"
#include "MeshComponents.h"
#include "NavMesh.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <queue>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace geometry::nav {

	namespace {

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

		inline bool same(const Vec2d& a, const Vec2d& b) {
			return a.x == b.x && a.y == b.y;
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

		inline Vec2i64 cornerSum(const NavView& mesh, const NavTriangle& t) {
			return mesh.vertex(t.v[0]) + mesh.vertex(t.v[1]) + mesh.vertex(t.v[2]);
		}

		inline Vec2i64 edgeSum(const NavView& mesh, const NavTriangle& t, int e) {
			return mesh.vertex(t.v[e]) + mesh.vertex(t.v[(e + 1) % 3]);
		}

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

		Vec2i64 roundToMm(const Vec2d& p) {
			return {static_cast<std::int64_t>(std::llround(p.x)), static_cast<std::int64_t>(std::llround(p.y))};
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
		template <typename Belief>
		inline bool knowsBlocker(const NavView& mesh, std::int64_t blocker, const Belief& belief) {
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
		template <typename Belief> inline bool traversable(const NavView& mesh, std::int32_t tri, const Belief& belief) {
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
		template <typename Belief, typename Touch>
		std::int32_t standOn(const NavView& mesh, std::int32_t tri, const Vec2i64& p, const Belief& belief, Touch&& touch) {
			if (tri >= 0) {
				touch(tri);
			}
			if (tri < 0 || traversable(mesh, tri, belief)) {
				return tri;
			}
			std::int32_t		   best = -1;
			std::array<Vec2i64, 3> bestCorners;
			auto				   consider = [&](std::int32_t u) {
				  if (u < 0) {
					  return;
				  }
				  touch(u);
				  if (!traversable(mesh, u, belief)) {
					  return;
				  }
				  const NavTriangle&	 t = mesh.triangle(u);
				  std::array<Vec2i64, 3> corners{mesh.vertex(t.v[0]), mesh.vertex(t.v[1]), mesh.vertex(t.v[2])};
				  std::sort(corners.begin(), corners.end());
				  if (best < 0 || corners < bestCorners) {
					  best		  = u;
					  bestCorners = corners;
				  }
			};
			const NavTriangle& t = mesh.triangle(tri);
			for (int e = 0; e < 3; ++e) {
				const Vec2i64& a = mesh.vertex(t.v[e]);
				const Vec2i64& b = mesh.vertex(t.v[(e + 1) % 3]);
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
				} else if (orientation(a, b, p) == Orientation::Collinear) {
					consider(t.neighbor[e]);
				}
			}
			return best >= 0 ? best : tri;
		}

		[[nodiscard]] std::int64_t discDiameterMm(std::int64_t agentRadiusMm) {
			return (agentRadiusMm > 0) ? agentRadiusMm * 2 : 0;
		}

		// Collapse consecutive duplicate points and points collinear with their
		// neighbours (the middle of three collinear points carries no information).
		void appendTaut(std::vector<Vec2i64>& out, const Vec2i64& p) {
			if (!out.empty() && out.back() == p) {
				return;
			}
			if (out.size() >= 2) {
				const Vec2i64& a = out[out.size() - 2];
				const Vec2i64& b = out[out.size() - 1];
				if (orientation(a, b, p) == Orientation::Collinear) {
					// b is redundant: a, b, p are collinear; the funnel advances
					// monotonically, so p extends past b along the same ray.
					out.back() = p;
					return;
				}
			}
			out.push_back(p);
		}

		// Does a disc need to keep its radius from corner i of triangle t? Only if some
		// triangle around that vertex is one this query cannot cross, or the vertex is on the
		// mesh boundary. A vertex in open ground (a seam's split vertex, a free diagonal's
		// end) is no obstacle, and pulling a portal in from it would bend paths at nothing.
		bool isCorner(const NavView& mesh, std::int32_t t, int i, const SearchBelief& belief) {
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
		struct PortalSpan {
			Vec2d left;
			Vec2d right;
		};

		// What a vertex's star holds, for isCorner: nothing a walker can be stopped by
		// (open ground, never a corner), common-knowledge terrain (a corner for every
		// query), the mesh boundary (a corner for every query), or walls and doors (a
		// corner or not by belief, so walked per query).
		enum class Star : std::uint8_t { Unknown, Open, Boundary, Obstacle, Walls };

		Star starOf(const NavView& mesh, std::int32_t t, int i) {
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

			Star starAt(const NavView& mesh, std::int32_t t, int i) {
				const std::uint32_t v = mesh.triangle(t).v[i];
				if (const Star* known = star.find(v)) {
					return *known;
				}
				const Star s = starOf(mesh, t, i);
				star.insert(v, s);
				return s;
			}
		};

		// Whether a vertex is a corner for one search: from its star alone, except round
		// walls (a corner or not by the belief); those are walked once and kept here.
		struct CornerAnswers {
			IncrementalHashMap<std::uint32_t, std::uint8_t, IdHash> known; // by vertex: 1 a corner, 0 not

			bool at(const NavView& mesh, StarMemo& stars, std::int32_t t, int i, const SearchBelief& belief) {
				const Star s = stars.starAt(mesh, t, i);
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
		//    at least the radius from every obstacle edge the belief holds (a free apex).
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

			bool admits(
				const NavView&		mesh,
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
			static bool holdsApexWall(const NavView& mesh, std::int64_t apexWall, const SearchBelief& belief) {
				if (apexWall == kNoBlocker || belief.truth) {
					return true;
				}
				return apexWall != kMixedWallsBlocker && knowsBlocker(mesh, apexWall, belief);
			}

			// Whether a face carrying `blocker` blocks for this belief wherever no door spans it:
			// common-knowledge terrain and the mesh edge always, a wall or a blocker group when
			// the belief holds it.
			static bool holdsBlocker(const NavView& mesh, std::int64_t blocker, const SearchBelief& belief) {
				if (blocker == kNoBlocker) {
					return false;
				}
				return blocker < 0 || knowsBlocker(mesh, blocker, belief);
			}

			// `boundHolds`: the belief holds the blocker that set the stored all-walls width, on a
			// face no door spans, from a triangle that is no wall face, so its width is that one.
			bool measure(
				const NavView&		mesh,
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
				if (!belief.truth) {
					// A wall face the belief crosses: a wall it does not hold. Every fan triangle
					// is asked, and so touched.
					auto unheldWall = [&](std::int32_t triangle) {
						return !blocked(triangle) && mesh.triangle(triangle).faceBlocker > 0;
					};
					if (corridor::anyAroundVertex(mesh, tri, corner, unheldWall)) {
						restamp();
						if (corridor::clearOfObstacles(mesh, blocked, firstVisit, tri, mesh.vertex(corner), radiusMm, queue)) {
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
		template <typename CornerAt>
		inline PortalSpan portalSpan(const NavView& mesh, std::int32_t t, int e, double radius, CornerAt&& cornerAt) {
			const NavTriangle& tri = mesh.triangle(t);
			PortalSpan		   span{toD(mesh.vertex(tri.v[e])), toD(mesh.vertex(tri.v[(e + 1) % 3]))};
			if (radius <= 0.0) {
				return span;
			}
			const Vec2d	 dir = span.right - span.left;
			const double len = lengthD(dir);
			if (len <= 0.0) {
				return span;
			}
			const Vec2d	 unit	   = dir * (1.0 / len);
			const bool	 leftEnd   = cornerAt(e);
			const bool	 rightEnd  = cornerAt((e + 1) % 3);
			const double off	   = std::min(radius, leftEnd && rightEnd ? len * 0.5 : len);
			const Vec2d	 tail	   = span.left;
			if (leftEnd) {
				span.left = tail + unit * off;
			}
			if (rightEnd) {
				span.right = span.right - unit * off;
			}
			return span;
		}

		// A portal as the string-pull reads it, with the search label that enters
		// through it (-1 where none does: the final string-pull).
		struct Portal {
			Vec2d		 left;
			Vec2d		 right;
			std::int32_t label = -1;
		};

		// A corridor's funnel: the last corner its taut path bends at (apex), the path
		// length to it, and the cone of directions from the apex that pass every portal
		// since, bounded by `left` and `right`. A bound equal to the apex is open. Each
		// point records the label whose portal it came from, so a bend can look back.
		struct Funnel {
			Vec2d		 apex;
			Vec2d		 left;
			Vec2d		 right;
			double		 length	   = 0.0;
			std::int32_t apexFrom  = -1;
			std::int32_t leftFrom  = -1;
			std::int32_t rightFrom = -1;
			std::int32_t start	   = 0; // which start the corridor runs from
		};

		// `cost`: what the start already costs, so every length read off the funnel has it.
		inline Funnel funnelAt(const Vec2d& p, std::int32_t from, std::int32_t start, double cost) {
			return {p, p, p, cost, from, from, from, start};
		}

		// One portal into a funnel that needs no bend for it: narrow the bounds and say so,
		// or leave the funnel as it was and say a bend is due.
		inline bool narrow(Funnel& f, const Portal& p) {
			const bool rightTightens = area2(f.apex, f.right, p.right) <= 0.0;
			if (rightTightens && !same(f.apex, f.right) && area2(f.apex, f.left, p.right) <= 0.0) {
				return false;
			}
			const bool leftTightens = area2(f.apex, f.left, p.left) >= 0.0;
			const Vec2d right	   = rightTightens ? p.right : f.right;
			if (leftTightens && !same(f.apex, f.left) && area2(f.apex, right, p.left) >= 0.0) {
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
		inline bool pull(Funnel& f, const std::vector<Portal>& portals, std::vector<Vec2i64>* bends) {
			bool		 lostHistory = false;
			std::int64_t leftIdx	 = -1;
			std::int64_t rightIdx	 = -1;
			auto		 bendAt		 = [&](const Vec2d& p, std::int32_t from, std::int64_t idx) {
				if (bends != nullptr) {
					appendTaut(*bends, roundToMm(p));
				}
				f.length += distanceD(f.apex, p);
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
				const Portal& p = portals[static_cast<std::size_t>(i)];
				// Tighten the right bound.
				if (area2(f.apex, f.right, p.right) <= 0.0) {
					if (same(f.apex, f.right) || area2(f.apex, f.left, p.right) > 0.0) {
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
				if (area2(f.apex, f.left, p.left) >= 0.0) {
					if (same(f.apex, f.left) || area2(f.apex, f.right, p.left) < 0.0) {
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

		// A lower bound on the walk from the corridor's start to `target` that leaves the
		// corridor through `portal` (the portal the funnel was last pulled through). Every
		// such walk reaches the apex and crosses the portal: straight to the part the cone
		// sees, or round a bound to the part past it. So the least of those three, each to
		// its best crossing and then straight on, is no longer than any of them.
		inline double walkVia(const Funnel& f, const Portal& portal, const Vec2d& target) {
			// The common case first: the straight line from the apex to the target crosses
			// the portal where the cone sees it, and nothing is shorter than that line.
			const double sideApex	= area2(portal.left, portal.right, f.apex);
			const double sideTarget = area2(portal.left, portal.right, target);
			if ((sideApex > 0.0 && sideTarget < 0.0) || (sideApex < 0.0 && sideTarget > 0.0)) {
				const Vec2d x = f.apex + (target - f.apex) * (sideApex / (sideApex - sideTarget));
				if (area2(f.apex, target, portal.left) * area2(f.apex, target, portal.right) <= 0.0 &&
					(same(f.left, f.apex) || area2(f.apex, f.left, x) >= 0.0) && (same(f.right, f.apex) || area2(f.apex, f.right, x) <= 0.0)) {
					return f.length + distanceD(f.apex, target);
				}
			}
			const Vec2d d  = portal.right - portal.left;
			double		lo = 0.0;
			double		hi = 1.0;
			// Keep the points of the portal on the inner side of a bound: area2 against the
			// bound's ray is linear along the portal.
			auto clip = [&](const Vec2d& bound, double side) {
				if (same(bound, f.apex)) {
					return;
				}
				const double a0 = side * area2(f.apex, bound, portal.left);
				const double a1 = side * area2(f.apex, bound, portal.right);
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
			auto via = [&](const Vec2d& from, double t0, double t1) {
				const Vec2d x = shortestCrossing(portal.left + d * t0, portal.left + d * t1, from, target);
				return distanceD(from, x) + distanceD(x, target);
			};
			double best = via(f.apex, lo, hi);
			if (lo > 0.0) {
				best = std::min(best, distanceD(f.apex, f.left) + via(f.left, 0.0, lo));
			}
			if (hi < 1.0) {
				best = std::min(best, distanceD(f.apex, f.right) + via(f.right, hi, 1.0));
			}
			return f.length + best;
		}

		// The corridor's taut length to p once p is pulled in as its last portal.
		double lengthTo(const Funnel& f, const Vec2d& p) {
			return f.length + distanceD(f.apex, p);
		}

		// A search label: one corridor's funnel reaching a state (triangle, entry edge),
		// with the portal it entered by and the label it came from.
		struct Label {
			Funnel		 funnel;
			Portal		 entry;
			double		 best	  = 0.0;
			std::int32_t state	  = -1;
			std::int32_t cameFrom = -1;
			bool		 closed	  = false;
			bool		 exact	  = false; // best is the corridor's taut length to goal `goal`
			std::int32_t goal	  = -1;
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
		inline double reachTo(const Funnel& f, const Vec2d& p) {
			if (!same(f.left, f.apex) && area2(f.apex, f.left, p) < 0.0) {
				return f.length + distanceD(f.apex, f.left) + distanceD(f.left, p);
			}
			if (!same(f.right, f.apex) && area2(f.apex, f.right, p) > 0.0) {
				return f.length + distanceD(f.apex, f.right) + distanceD(f.right, p);
			}
			return f.length + distanceD(f.apex, p);
		}

		inline std::array<double, 3> reachOf(const Funnel& f, const Portal& portal) {
			return {reachTo(f, portal.left), reachTo(f, portal.right), reachTo(f, (portal.left + portal.right) * 0.5)};
		}

		// Is a corridor reaching a portal with lengths `a` at least as short as one with `b`?
		inline bool noLonger(const std::array<double, 3>& a, const std::array<double, 3>& b) {
			return a[0] <= b[0] && a[1] <= b[1] && a[2] <= b[2];
		}

		// How much longer than straight a corridor's taut way is from its funnel's bound to the
		// portal's end past it. The portals between can bend it again, which the funnel, holding
		// one bound a side, doesn't show: past a bound its reach is a lower bound, short of the
		// taut length by at most this.
		struct Detours {
			double left	 = 0.0;
			double right = 0.0;
		};

		// Where a funnel's lengths to the points of one stretch of a portal are measured from:
		// straight from `at`, `length` along, and up to `detour` more.
		struct ReachFrom {
			Vec2d  at;
			double length = 0.0;
			double detour = 0.0;
		};

		inline ReachFrom reachFrom(const Funnel& f, const Detours& detours, const Vec2d& p) {
			if (!same(f.left, f.apex) && area2(f.apex, f.left, p) < 0.0) {
				return {f.left, f.length + distanceD(f.apex, f.left), detours.left};
			}
			if (!same(f.right, f.apex) && area2(f.apex, f.right, p) > 0.0) {
				return {f.right, f.length + distanceD(f.apex, f.right), detours.right};
			}
			return {f.apex, f.length, 0.0};
		}

		// Does corridor `a` reach every point of `portal` at least as cheaply as `b`? Never yes
		// where it doesn't: a's most is held against b's least. Where the two are level the lower
		// start wins, so a corridor from a higher start than b's has to be cheaper everywhere.
		// Each reach is up to three stretches measured from one point apiece, and on a stretch the
		// difference of two distances turns only where the line through both points meets the
		// portal, so its ends and that crossing are all there is to ask.
		bool reachesNoDearer(const Funnel& a, const Detours& detoursA, const Funnel& b, const Detours& detoursB, const Portal& portal) {
			const Vec2d	 along	= portal.right - portal.left;
			const double length = lengthD(along);
			const bool	 level	= a.start <= b.start;
			auto		 at		= [&](double u) { return portal.left + along * u; };
			auto		 holdsAt = [&](const ReachFrom& fromA, const ReachFrom& fromB, double u) {
				// Past one shared bound by one way, both take the same detour.
				const bool	 together = same(fromA.at, fromB.at) && fromA.detour == fromB.detour;
				const double byA	  = fromA.length + distanceD(fromA.at, at(u)) + (together ? 0.0 : fromA.detour);
				const double byB	  = fromB.length + distanceD(fromB.at, at(u));
				return byA < byB || (level && byA == byB);
			};
			for (const double u : {0.0, 1.0}) {
				if (!holdsAt(reachFrom(a, detoursA, at(u)), reachFrom(b, detoursB, at(u)), u)) {
					return false;
				}
			}
			if (length <= 0.0) {
				return true;
			}
			std::array<double, 6> cuts{0.0, 1.0};
			std::size_t			  count = 2;
			for (const Funnel* f : {&a, &b}) {
				for (const Vec2d* bound : {&f->left, &f->right}) {
					const double from = area2(f->apex, *bound, portal.left);
					const double to	  = area2(f->apex, *bound, portal.right);
					if ((from < 0.0 && to > 0.0) || (from > 0.0 && to < 0.0)) {
						cuts[count++] = from / (from - to);
					}
				}
			}
			std::sort(cuts.begin(), cuts.begin() + static_cast<std::ptrdiff_t>(count));
			const Vec2d unit = along * (1.0 / length);
			for (std::size_t i = 0; i + 1 < count; ++i) {
				const double	lo	  = cuts[i];
				const double	hi	  = cuts[i + 1];
				const Vec2d		mid	  = at((lo + hi) * 0.5);
				const ReachFrom fromA = reachFrom(a, detoursA, mid);
				const ReachFrom fromB = reachFrom(b, detoursB, mid);
				if (!holdsAt(fromA, fromB, lo) || !holdsAt(fromA, fromB, hi)) {
					return false;
				}
				const Vec2d	 offA	= fromA.at - portal.left;
				const Vec2d	 offB	= fromB.at - portal.left;
				const double alongA = (offA.x * unit.x + offA.y * unit.y) / length;
				const double alongB = (offB.x * unit.x + offB.y * unit.y) / length;
				const double awayA	= std::abs(offA.x * unit.y - offA.y * unit.x);
				const double awayB	= std::abs(offB.x * unit.y - offB.y * unit.x);
				// Both on the portal's line, the difference turns at each; both as far off it,
				// nowhere between the ends.
				std::array<double, 2> turns{alongA, alongB};
				if (awayA != awayB) {
					turns.fill((alongA * awayB - alongB * awayA) / (awayB - awayA));
				} else if (awayA != 0.0) {
					continue;
				}
				for (const double turn : turns) {
					if (turn > lo && turn < hi && !holdsAt(fromA, fromB, turn)) {
						return false;
					}
				}
			}
			return true;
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
			std::int32_t  start = 0;
		};
		// With several starts, equal scores go to the lower start first, so among walks of equal
		// cost its walk is the one accepted.
		template <bool kSeveral> struct NodeWorse {
			bool operator()(const Node& a, const Node& b) const {
				if (a.f != b.f) {
					return a.f > b.f;
				}
				if constexpr (kSeveral) {
					if (a.start != b.start) {
						return a.start > b.start;
					}
				}
				if (a.near != b.near) {
					return a.near > b.near;
				}
				if constexpr (kSeveral) {
					if (a.tie == b.tie) {
						return a.label > b.label;
					}
				}
				return a.tie > b.tie;
			}
		};

		// Where one A* runs from and to: points, and the triangles they stand on.
		struct StartEnd {
			Vec2i64		 at;
			std::int32_t tri  = -1;
			double		 cost = 0.0; // what the walk already costs here
			double		 cap  = 0.0; // the most a walk from here may cost, starting cost included
		};
		struct Ends {
			std::vector<StartEnd>	  starts;
			std::vector<Vec2i64>	  goals;
			std::vector<std::int32_t> goalTris;
			double					  cap = std::numeric_limits<double>::infinity(); // kSeveral: the most any walk may cost
		};

		// One A* from its starts toward its goals, run a slice at a time (see SearchState).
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
		//
		// kSeveral is the sweep from several starts, or one that answers every goal and not
		// only the nearest. The two share the states, the expansion and its gates, the funnel
		// and its string-pull, the bound a label is scored by, and the accepting of a goal at
		// its exact walk. A funnel's length begins at its start's cost, so scores and walks are
		// whole costs in both. They differ in:
		//  - What a state keeps. The plain sweep keeps kLabelsPerState corridors and drops one
		//    by its reach to three points of the portal, each reach a lower bound past the
		//    funnel's cone, so it can miss the shortest walk by a little. Corridors from
		//    different starts can each be the cheapest to a stretch of one long portal, and
		//    those of one start to different goals, so kSeveral keeps every corridor that some
		//    point of the portal is reached cheapest by, compared exactly (reachesNoDearer).
		//  - A bend. For that comparison kSeveral always resumes as the string-pull does; the
		//    plain sweep restarts the cone where that keeps its scores bounds (see advance).
		//  - A goal's exact walk, always a label of its own in kSeveral.
		//  - The cap: one for the plain sweep, one a start for kSeveral (see leave).
		//  - Answering every goal, a label is scored to the nearest goal still open, and scored
		//    again when it is next to pop after one was answered.
		//  - Work: kSeveral also charges its comparisons, replays, and rescoring (sideWork).
		template <bool kSeveral> class Sweep {
		  public:
			Sweep(const NavView& mesh, Ends endsIn, std::int64_t agentRadiusMm, const SearchBelief& beliefIn, Touched& touchedIn, bool everyGoalIn = false)
				: ends(std::move(endsIn)), belief(beliefIn), touched(touchedIn), everyGoal(everyGoalIn) {
				diameterMm = discDiameterMm(agentRadiusMm);
				radiusMm   = agentRadiusMm;
				radius	   = static_cast<double>(agentRadiusMm);
				// Scores are bounds on unrounded walks and a cost is the rounded walk's, so the
				// cap takes a millimetre's slack: a walk costing the cap to within rounding is kept.
				for (StartEnd& start : ends.starts) {
					start.cap += 1.0;
				}
				costCap = kSeveral ? ends.cap : ends.starts.front().cap;
				for (const Vec2i64& g : ends.goals) {
					goalsD.push_back(toD(g));
				}
				goalLabels.assign(kSeveral ? ends.goals.size() : 0, -1);
				goalWalks.resize(kSeveral ? ends.goals.size() : 0);
				listOpenGoals();
				goalsShareTriangle = std::all_of(ends.goalTris.begin(), ends.goalTris.end(), [&](std::int32_t t) { return t == ends.goalTris.front(); });

				for (std::size_t i = 0; i < ends.starts.size(); ++i) {
					const StartEnd&	   from	 = ends.starts[i];
					const Vec2d		   fromD = toD(from.at);
					const std::int32_t id	 = static_cast<std::int32_t>(labels.size());
					Label			   first;
					first.funnel = funnelAt(fromD, id, static_cast<std::int32_t>(i), from.cost);
					first.entry	 = {fromD, fromD, id};
					first.best	 = score(first.funnel, first.entry);
					first.state	 = stateId(from.tri, kStartEntry);
					if (kSeveral && first.best > from.cap) {
						leave(first.funnel);
						continue;
					}
					addLabel(first);
					open.push({first.best, nearest(fromD), tieOf(mesh, mesh.triangle(from.tri), from.at + from.at, fromD), id, first.funnel.start});
				}
				rootLabels	= static_cast<std::int32_t>(labels.size());
				peakOpenSet = static_cast<std::int64_t>(open.size());
			}

			// Work until `budget` units are spent (an expansion kWorkPerExpansion of
			// them, the wall gate's reads and lookups theirs) or `expansionCap` labels are closed, then Running; a
			// pop that expands nothing (a goal tried at its exact walk) is still made at the
			// limit, so the same labels pop in the same order however the work is sliced.
			SearchProgress step(const NavView& mesh, StarMemo& stars, BeliefClearance& clearance, std::int64_t budget, std::int64_t expansionCap);

			// The answer's walk (Found): its points into `out`, and its length.
			double answer(std::vector<Vec2i64>& out) {
				return walkCorridor(goalLabel, labels[static_cast<std::size_t>(goalLabel)].goal, out);
			}
			std::int32_t answerGoal() const { return labels[static_cast<std::size_t>(goalLabel)].goal; }
			std::int32_t answerStart() const { return labels[static_cast<std::size_t>(goalLabel)].funnel.start; }

			// Answering every goal: goal `goal`'s walk, once it has one.
			bool		 answered(std::size_t goal) const { return goalLabels[goal] >= 0; }
			double		 costTo(std::size_t goal) const { return labels[static_cast<std::size_t>(goalLabels[goal])].best; }
			std::int32_t startTo(std::size_t goal) const { return labels[static_cast<std::size_t>(goalLabels[goal])].funnel.start; }
			double		 walkTo(std::size_t goal, std::vector<Vec2i64>& out) { return walkCorridor(goalLabels[goal], static_cast<std::int32_t>(goal), out); }

			std::int64_t nodesExpanded = 0; // labels popped and closed (each expanded once)
			std::int64_t peakOpenSet   = 0;
			std::int64_t sideWork	   = 0; // kSeveral: work units beyond the expansions and the wall gate
			bool		 limited	   = false; // a corridor was left untried for the cost cap

		  private:
			static constexpr int kStartEntry = 3;
			static std::int32_t	 stateId(std::int32_t tri, int entry) { return tri * 4 + entry; }

			// What sideWork counts, at a rough share of an expansion's kWorkPerExpansion; as there,
			// from counting what each does.
			static constexpr std::int64_t kWorkPerComparison = 2; // reachesNoDearer
			static constexpr std::int64_t kWorkPerReplayed	 = 1; // a portal pulled again
			static constexpr std::int64_t kWorkPerRescore	 = 6;
			static constexpr std::int64_t kGoalsPerWork		 = 8; // goals looked through for one score
			void						  chargeReplay() { sideWork += static_cast<std::int64_t>(replay.size()) * kWorkPerReplayed; }
			void						  chargeGoals() { sideWork += static_cast<std::int64_t>(openGoals.size()) / kGoalsPerWork; }

			std::uint64_t tieOf(const NavView& mesh, const NavTriangle& t, const Vec2i64& entry, const Vec2d& apex) const {
				const Vec2i64 corners = cornerSum(mesh, t);
				std::uint64_t key	  = mixKey(static_cast<std::uint64_t>(corners.x), static_cast<std::uint64_t>(corners.y));
				key					  = mixKey(mixKey(key, static_cast<std::uint64_t>(entry.x)), static_cast<std::uint64_t>(entry.y));
				return mixKey(mixKey(key, std::bit_cast<std::uint64_t>(apex.x)), std::bit_cast<std::uint64_t>(apex.y));
			}

			double score(const Funnel& f, const Portal& portal) const {
				if constexpr (kSeveral) {
					// The same least, asking walkVia only of the goals nearer the apex in a line
					// than the best so far: with many goals, most aren't.
					const auto away2 = [&](const Vec2d& g) {
						const Vec2d to = g - f.apex;
						return to.x * to.x + to.y * to.y;
					};
					const Vec2d& nearestGoal = *std::min_element(openGoals.begin(), openGoals.end(), [&](const Vec2d& a, const Vec2d& b) { return away2(a) < away2(b); });
					double		 least		 = walkVia(f, portal, nearestGoal);
					for (const Vec2d& g : openGoals) {
						const double beyond = least - f.length;
						if (away2(g) < beyond * beyond) {
							least = std::min(least, walkVia(f, portal, g));
						}
					}
					return least;
				}
				double best = walkVia(f, portal, goalsD[0]);
				for (std::size_t k = 1; k < goalsD.size(); ++k) {
					best = std::min(best, walkVia(f, portal, goalsD[k]));
				}
				return best;
			}

			double nearest(const Vec2d& p) const {
				const std::vector<Vec2d>& to   = kSeveral ? openGoals : goalsD;
				double					  best = distanceD(p, to[0]);
				for (std::size_t k = 1; k < to.size(); ++k) {
					best = std::min(best, distanceD(p, to[k]));
				}
				return best;
			}

			bool holdsGoal(std::int32_t tri) const { return std::find(ends.goalTris.begin(), ends.goalTris.end(), tri) != ends.goalTris.end(); }

			// Expands no neighbour when popped: a goal's walk already pulled exactly, or a
			// corridor in the triangle every goal is in. With kSeveral there can be many of those in
			// a row, so past a step's work only the walk that ends the search is made.
			bool expandsNothing(const Label& label, std::int32_t tri) const {
				if constexpr (kSeveral) {
					return label.exact && !everyGoal;
				}
				return label.exact || (goalsShareTriangle && holdsGoal(tri));
			}

			// The most a corridor may cost: with one start the cap is the sweep's.
			double capOf(const Funnel& f) const {
				if constexpr (kSeveral) {
					return std::min(costCap, ends.starts[static_cast<std::size_t>(f.start)].cap);
				} else {
					return costCap;
				}
			}

			// Leaves a corridor past its start's cap untried. It may be the cheapest way on, with
			// dearer ones already dropped for it, so no walk costing more than that cap is known to
			// be the least: the cap holds for every start from here on. Labels pop in order of
			// cost, so what was accepted before is under it.
			void leave(const Funnel& f) {
				limited = true;
				costCap = capOf(f);
			}

			void addLabel(const Label& label) {
				labels.push_back(label);
				if constexpr (kSeveral) {
					nextHeld.push_back(-1);
					detours.push_back({});
					scoredFor.push_back(openGoals.size());
				}
			}

			// The detours of a corridor that enters through `entry` from label `before`: the
			// string-pull from each bound the portal's end lies past, through the portals since.
			Detours detoursOf(const Funnel& f, const Portal& entry, std::int32_t before) {
				const auto detour = [&](const Vec2d& bound, std::int32_t from, const Vec2d& end, double side) {
					if (same(bound, f.apex) || side * area2(f.apex, bound, end) >= 0.0) {
						return 0.0;
					}
					replay.assign(1, {end, end, -1});
					if (from != entry.label) {
						replay.push_back(entry);
						for (std::int32_t at = before; at >= rootLabels && at != from; at = labels[static_cast<std::size_t>(at)].cameFrom) {
							replay.push_back(labels[static_cast<std::size_t>(at)].entry);
						}
					}
					std::reverse(replay.begin(), replay.end());
					Funnel taut = funnelAt(bound, -1, 0, 0.0);
					pull(taut, replay, nullptr);
					chargeReplay();
					return same(taut.apex, bound) ? 0.0 : lengthTo(taut, end) - distanceD(bound, end);
				};
				return {detour(f.left, f.leftFrom, entry.left, 1.0), detour(f.right, f.rightFrom, entry.right, -1.0)};
			}

			void listOpenGoals() {
				openGoals.clear();
				for (std::size_t k = 0; k < goalLabels.size(); ++k) {
					if (goalLabels[k] < 0) {
						openGoals.push_back(goalsD[k]);
					}
				}
			}

			// Pulls label li's corridor exactly to every goal in triangle ti still open, each walk a
			// label of its own that waits its turn in the open set, unless a walk as good waits.
			void pullToGoals(std::int32_t li, std::int32_t ti, const Node& cur) {
				for (std::size_t k = 0; k < ends.goalTris.size(); ++k) {
					if (ends.goalTris[k] != ti || goalLabels[k] >= 0) {
						continue;
					}
					Label walk	= labels[static_cast<std::size_t>(li)];
					walk.exact	= true;
					walk.closed = false;
					walk.goal	= static_cast<std::int32_t>(k);
					walk.best	= walkCorridor(li, walk.goal, points);
					chargeReplay();
					if (walk.best > capOf(walk.funnel)) {
						leave(walk.funnel);
						continue;
					}
					GoalWalk& known = goalWalks[k];
					if (known.cost < walk.best || (known.cost == walk.best && known.start <= walk.funnel.start)) {
						continue;
					}
					known = {walk.best, walk.funnel.start};
					open.push({walk.best, cur.near, cur.tie, static_cast<std::int32_t>(labels.size()), walk.funnel.start});
					addLabel(walk);
				}
				peakOpenSet = std::max(peakOpenSet, static_cast<std::int64_t>(open.size()));
			}

			// Every triangle round corner i of t, once per vertex for the sweep: what the
			// corner's star and walls answer depends on.
			void touchFan(const NavView& mesh, std::int32_t t, int i) {
				const std::uint32_t v = mesh.triangle(t).v[i];
				if (fanTouched.find(v) != nullptr) {
					return;
				}
				fanTouched.insert(v, 1);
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

			void advance(std::int32_t li, Funnel& funnel, const Portal& step, const Vec2d& a, const Vec2d& b);
			double walkCorridor(std::int32_t li, std::int32_t goal, std::vector<Vec2i64>& points);

			// The state's corridors, and for kSeveral the first of a list that nextHeld links.
			struct FirstHeld {
				std::int32_t first = -1;
			};
			using Held = std::conditional_t<kSeveral, FirstHeld, StateLabels>;

			// The best walk to a goal pulled so far.
			struct GoalWalk {
				double		 cost  = std::numeric_limits<double>::infinity();
				std::int32_t start = -1;
			};

			Ends				 ends;
			const SearchBelief&	 belief;
			Touched&			 touched;
			bool				 everyGoal = false;
			std::int64_t		 diameterMm	  = 0;
			std::int64_t		 radiusMm	  = 0;
			double				 radius		  = 0.0;
			double				 costCap	  = 0.0;
			std::int32_t		 rootLabels	  = 0; // the labels standing at a start come first
			std::vector<Vec2d>	 goalsD;
			bool				 goalsShareTriangle = true;
			std::int32_t		 goalLabel			= -1;

			std::vector<std::int32_t> goalLabels; // kSeveral: each goal's accepted walk
			std::vector<GoalWalk>	  goalWalks;
			std::vector<Vec2d>		  openGoals; // those with no accepted walk
			std::vector<std::int32_t> nextHeld;	 // by label
			std::vector<Detours>	  detours;	 // by label
			std::vector<std::size_t>  scoredFor; // by label: how many goals were open when it was scored

			std::vector<Label>												  labels;
			std::priority_queue<Node, std::vector<Node>, NodeWorse<kSeveral>> open;
			IncrementalHashMap<std::int32_t, Held, IdHash>					  heldMap; // by state
			IncrementalHashMap<std::uint32_t, std::uint8_t, IdHash> fanTouched;
			CornerAnswers										   corners;
			std::vector<Portal>									   replay;
			std::vector<Vec2i64>								   points; // a candidate corridor's string-pull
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
		// portal: one pulled in from both ends can shrink to a point. With kSeveral it always
		// resumes: a corridor whose reach is only a bound could put out one that is cheaper.
		template <bool kSeveral>
		void Sweep<kSeveral>::advance(std::int32_t li, Funnel& funnel, const Portal& step, const Vec2d& a, const Vec2d& b) {
			if (narrow(funnel, step)) {
				return;
			}
			// The bound the string-pull bends at: the left one when the step's right end
			// crosses it; else the right one, which is the step's own right end when that end
			// tightened the cone before the left end crossed it.
			const bool		   rightTightens	= area2(funnel.apex, funnel.right, step.right) <= 0.0;
			const bool		   rightCrossesLeft = rightTightens && !same(funnel.apex, funnel.right) && area2(funnel.apex, funnel.left, step.right) <= 0.0;
			const Vec2d		   bound			= rightCrossesLeft ? funnel.left : (rightTightens ? step.right : funnel.right);
			const std::int32_t from				= rightCrossesLeft ? funnel.leftFrom : (rightTightens ? step.label : funnel.rightFrom);
			replay.assign(1, step);
			if (!kSeveral && area2(a, b, bound) >= 0.0 && area2(a, b, funnel.apex) >= 0.0) {
				pull(funnel, replay, nullptr);
				return;
			}
			// Bending at the step's own end leaves no portal after it to resume with.
			replay.clear();
			if (from != step.label) {
				for (std::int32_t at = li; at >= rootLabels && at != from; at = labels[static_cast<std::size_t>(at)].cameFrom) {
					replay.push_back(labels[static_cast<std::size_t>(at)].entry);
				}
				std::reverse(replay.begin(), replay.end());
				replay.push_back(step);
			}
			funnel.length += distanceD(funnel.apex, bound);
			funnel.apex		 = bound;
			funnel.left		 = bound;
			funnel.right	 = bound;
			funnel.apexFrom	 = from;
			funnel.leftFrom	 = from;
			funnel.rightFrom = from;
			pull(funnel, replay, nullptr);
			if constexpr (kSeveral) {
				chargeReplay();
			}
		}

		// The string-pull of label li's corridor to goal `goal`, every portal from the start:
		// its points into `points`, and its length on top of the start's cost.
		template <bool kSeveral>
		double Sweep<kSeveral>::walkCorridor(std::int32_t li, std::int32_t goal, std::vector<Vec2i64>& out) {
			const Vec2d		goalD = goalsD[static_cast<std::size_t>(goal)];
			const StartEnd& start = ends.starts[static_cast<std::size_t>(labels[static_cast<std::size_t>(li)].funnel.start)];
			replay.clear();
			for (std::int32_t at = li; at >= 0; at = labels[static_cast<std::size_t>(at)].cameFrom) {
				const Label& label = labels[static_cast<std::size_t>(at)];
				if (label.cameFrom >= 0) {
					replay.push_back(label.entry);
				}
			}
			std::reverse(replay.begin(), replay.end());
			replay.push_back({goalD, goalD, -1});
			out.assign(1, start.at);
			Funnel taut = funnelAt(toD(start.at), -1, 0, start.cost);
			pull(taut, replay, &out);
			appendTaut(out, ends.goals[static_cast<std::size_t>(goal)]);
			return lengthTo(taut, goalD);
		}

		template <bool kSeveral>
		SearchProgress Sweep<kSeveral>::step(const NavView& mesh, StarMemo& stars, BeliefClearance& clearance, std::int64_t budget, std::int64_t expansionCap) {
			const auto		   spent  = [&] { return nodesExpanded * kWorkPerExpansion + clearance.work() + (kSeveral ? sideWork : 0); };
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
				if constexpr (kSeveral) {
					Label& label = labels[static_cast<std::size_t>(li)];
					if (everyGoal && label.exact && goalLabels[static_cast<std::size_t>(label.goal)] >= 0) {
						open.pop();
						continue;
					}
					// Goals answered since it was scored: the ones left may all be farther.
					if (!label.exact && scoredFor[static_cast<std::size_t>(li)] != openGoals.size()) {
						scoredFor[static_cast<std::size_t>(li)] = openGoals.size();
						label.best								= std::max(label.best, score(label.funnel, label.entry));
						sideWork += kWorkPerRescore;
						chargeGoals();
						open.pop();
						if (label.best > capOf(label.funnel)) {
							label.closed = true;
							leave(label.funnel);
						} else {
							open.push({label.best, nearest((label.entry.left + label.entry.right) * 0.5), cur.tie, li, cur.start});
						}
						continue;
					}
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
				if constexpr (kSeveral) {
					// A walk is taken when it pops at its exact length, as below.
					const Label& label = labels[static_cast<std::size_t>(li)];
					if (label.exact) {
						goalLabels[static_cast<std::size_t>(label.goal)] = li;
						if (!everyGoal || std::find(goalLabels.begin(), goalLabels.end(), -1) == goalLabels.end()) {
							goalLabel = li;
							return SearchProgress::Found;
						}
						listOpenGoals();
						continue;
					}
					if (holdsGoal(ti)) {
						pullToGoals(li, ti, cur);
						if (goalsShareTriangle) {
							continue;
						}
					}
				} else if (holdsGoal(ti)) {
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
						Label& at = labels[static_cast<std::size_t>(li)];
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
					Label walk	= labels[static_cast<std::size_t>(li)];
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
				const Funnel	   funnel = labels[static_cast<std::size_t>(li)].funnel;
				auto			   cornerAt = [&](int i) {
					touchFan(mesh, ti, i);
					return corners.at(mesh, stars, ti, i, belief);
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
					const Held	none;
					Held*		heldFound = heldMap.find(ns);
					const Held& held	  = heldFound != nullptr ? *heldFound : none;
					if constexpr (!kSeveral) {
						if (held.count == kLabelsPerState) {
							bool anyOpen = false;
							for (int k = 0; k < held.count; ++k) {
								anyOpen = anyOpen || !labels[static_cast<std::size_t>(held.ids[static_cast<std::size_t>(k)])].closed;
							}
							if (!anyOpen) {
								continue; // full of expanded corridors: nothing this one could take over
							}
						}
					}
					const std::int32_t label = static_cast<std::int32_t>(labels.size()); // the label a new one would take
					const PortalSpan   span	 = portalSpan(mesh, ti, e, radius, cornerAt);
					const Portal	   step{span.left, span.right, label};
					Funnel			   next = funnel;
					advance(li, next, step, toD(mesh.vertex(tri.v[e])), toD(mesh.vertex(tri.v[(e + 1) % 3])));
					// Width gate (walls): the same squeeze measured against what this belief
					// blocks, walls included, where the stored width admits the disc, since it is
					// never wider. Skipped for the start state like the stored gate, so a walker
					// already standing in a gap can leave his triangle. Asked only once the cheaper
					// discards below have kept the step.
					auto passes = [&] { return apex < 0 || clearance.admits(mesh, ti, apex, diameterMm, radiusMm, belief, touched); };
					const double score = this->score(next, step);
					if constexpr (kSeveral) {
						chargeGoals();
						if (score > capOf(next)) {
							if (capOf(next) < costCap && passes()) {
								leave(next);
							}
							continue;
						}
					} else if (score > costCap) {
						limited = limited || passes();
						continue;
					}
					const auto labelled = [&] {
						Label fresh;
						fresh.funnel   = next;
						fresh.entry	   = step;
						fresh.best	   = score;
						fresh.state	   = ns;
						fresh.cameFrom = li;
						return fresh;
					};
					const auto push = [&](std::int32_t id) {
						open.push({score, nearest((step.left + step.right) * 0.5), tieOf(mesh, mesh.triangle(nb), edgeSum(mesh, tri, e), next.apex), id, next.start});
						peakOpenSet = std::max(peakOpenSet, static_cast<std::int64_t>(open.size()));
					};
					if constexpr (kSeveral) {
						const Detours around = detoursOf(next, step, li);
						bool		  beaten = false;
						for (std::int32_t id = held.first; id >= 0 && !beaten; id = nextHeld[static_cast<std::size_t>(id)]) {
							sideWork += kWorkPerComparison;
							beaten = reachesNoDearer(labels[static_cast<std::size_t>(id)].funnel, detours[static_cast<std::size_t>(id)], next, around, step);
						}
						if (beaten || !passes()) {
							continue;
						}
						addLabel(labelled());
						detours.back() = around;
						// Whatever a corridor this one beats would have beaten, this one beats.
						std::int32_t first = held.first;
						for (std::int32_t* link = &first; *link >= 0;) {
							const std::int32_t id = *link;
							sideWork += kWorkPerComparison;
							if (reachesNoDearer(next, around, labels[static_cast<std::size_t>(id)].funnel, detours[static_cast<std::size_t>(id)], step)) {
								labels[static_cast<std::size_t>(id)].closed = true;
								*link										= nextHeld[static_cast<std::size_t>(id)];
							} else {
								link = &nextHeld[static_cast<std::size_t>(id)];
							}
						}
						nextHeld.back() = first;
						if (heldFound != nullptr) {
							heldFound->first = label;
						} else {
							heldMap.insert(ns, {label});
						}
						push(label);
						continue;
					} else {
						std::int32_t				slot   = -1; // the label this corridor takes over, if any
						bool						beaten = false;
						const std::array<double, 3> reach  = held.count > 0 ? reachOf(next, step) : std::array<double, 3>{};
						// The discards that cost no width search: beaten by a corridor the state holds
						// (before this one retires any), or the state full with nothing this one may
						// take over.
						std::array<std::array<double, 3>, kLabelsPerState> otherReaches{};
						int												   dominated = 0;
						bool											   discard	 = false;
						for (int k = 0; k < held.count; ++k) {
							const Label& other = labels[static_cast<std::size_t>(held.ids[static_cast<std::size_t>(k)])];
							otherReaches[static_cast<std::size_t>(k)] = reachOf(other.funnel, step);
							if (other.exact ? score >= other.best : noLonger(otherReaches[static_cast<std::size_t>(k)], reach)) {
								discard = dominated < 2;
								break;
							}
							dominated += (!other.closed && !other.exact && noLonger(reach, otherReaches[static_cast<std::size_t>(k)])) ? 1 : 0;
						}
						if (!discard && dominated == 0 && held.count == kLabelsPerState) {
							discard = std::none_of(held.ids.begin(), held.ids.begin() + held.count, [&](std::int32_t id) {
								const Label& other = labels[static_cast<std::size_t>(id)];
								return !other.closed && !other.exact && other.best > score;
							});
						}
						if (discard || !passes()) {
							continue;
						}
						for (int k = 0; k < held.count && !beaten; ++k) {
							Label&						 other		= labels[static_cast<std::size_t>(held.ids[static_cast<std::size_t>(k)])];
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
								const Label&	   other = labels[static_cast<std::size_t>(id)];
								if (!other.closed && !other.exact && other.best > score && (slot < 0 || other.best > labels[static_cast<std::size_t>(slot)].best)) {
									slot = id;
								}
							}
							if (slot < 0) {
								continue;
							}
						}
						Label fresh = labelled();
						if (slot < 0) {
							slot = label;
							if (heldFound != nullptr) {
								heldFound->ids[static_cast<std::size_t>(heldFound->count++)] = label;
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
						push(slot);
					}
				}
			}
			return SearchProgress::Exhausted;
		}

	} // namespace

	std::int32_t locateTriangle(const NavMesh& mesh, const Vec2i64& p) {
		const NavGrid& g = mesh.grid;
		// Empty mesh or grid not built (no triangles): off-mesh.
		if (g.cols == 0 || g.rows == 0) {
			return -1;
		}
		// Reject p outside the mesh AABB immediately.
		if (p.x < g.minPt.x || p.y < g.minPt.y || p.x > g.maxPt.x || p.y > g.maxPt.y) {
			return -1;
		}
		// Map p to its grid cell (safe: p is within [minPt, maxPt]).
		const std::int32_t col = static_cast<std::int32_t>((p.x - g.minPt.x) / g.cellSize);
		const std::int32_t row = static_cast<std::int32_t>((p.y - g.minPt.y) / g.cellSize);
		// Clamp to valid cell range (can happen when p == maxPt exactly).
		const std::int32_t c	   = col < g.cols ? col : g.cols - 1;
		const std::int32_t r	   = row < g.rows ? row : g.rows - 1;
		const std::int32_t cellIdx = r * g.cols + c;
		const std::int32_t begin   = g.cellStart[static_cast<std::size_t>(cellIdx)];
		const std::int32_t end	   = g.cellStart[static_cast<std::size_t>(cellIdx) + 1];
		// A point on an edge or vertex is in several triangles: the one whose sorted
		// corners come first answers, so the answer is the geometry's, as
		// PatchableMesh::locate's is.
		std::int32_t		   best = -1;
		std::array<Vec2i64, 3> bestCorners;
		for (std::int32_t i = begin; i < end; ++i) {
			const std::int32_t ti = g.candidates[static_cast<std::size_t>(i)];
			const NavTriangle& t  = mesh.triangles[static_cast<std::size_t>(ti)];
			const Vec2i64&	   v0 = mesh.vertices[t.v[0]];
			const Vec2i64&	   v1 = mesh.vertices[t.v[1]];
			const Vec2i64&	   v2 = mesh.vertices[t.v[2]];
			const Orientation  o0 = orientation(v0, v1, p);
			const Orientation  o1 = orientation(v1, v2, p);
			const Orientation  o2 = orientation(v2, v0, p);
			if (o0 == Orientation::Clockwise || o1 == Orientation::Clockwise || o2 == Orientation::Clockwise) {
				continue;
			}
			if (o0 == Orientation::CounterClockwise && o1 == Orientation::CounterClockwise && o2 == Orientation::CounterClockwise) {
				return ti;
			}
			std::array<Vec2i64, 3> corners{v0, v1, v2};
			std::sort(corners.begin(), corners.end());
			if (best < 0 || corners < bestCorners) {
				best		= ti;
				bestCorners = corners;
			}
		}
		return best;
	}

	std::int32_t standingTriangle(const NavView& meshIn, const Vec2i64& p, const BeliefFilter& belief) {
		const NavView	   mesh = meshIn.resolved().from(p);
		const std::int32_t tri	= standOn(mesh, mesh.locate(reduce(p, mesh.periodMm)), Vec2i64{0, 0}, belief, [](std::int32_t) {});
		return tri >= 0 && traversable(mesh, tri, belief) ? tri : -1;
	}

	SearchBelief copyBelief(const BeliefFilter& belief) {
		SearchBelief out;
		out.truth = belief.knownSegments == nullptr;
		if (!out.truth) {
			out.knownSegments.assign(belief.knownSegments->begin(), belief.knownSegments->end());
			std::sort(out.knownSegments.begin(), out.knownSegments.end());
			if (belief.knownOpenings != nullptr) {
				out.knownOpenings.assign(belief.knownOpenings->begin(), belief.knownOpenings->end());
				std::sort(out.knownOpenings.begin(), out.knownOpenings.end());
			}
		}
		return out;
	}

	struct SearchState::Impl {
		explicit Impl(SearchArgs argsIn) : args(std::move(argsIn)) {}

		SearchArgs	   args;
		SearchProgress progress = SearchProgress::Running;
		bool		   begun	= false;
		PathResult	   answer;
		std::int32_t   goal = -1;
		Touched		   touched;
		StarMemo	   stars;
		BeliefClearance clearance;
		// Work units charged to step's callers (an expansion kWorkPerExpansion of them, the
		// wall gate's reads and lookups theirs). A step is charged at most its grant and one
		// expansion; what its last expansion read past that is charged to the steps after it.
		std::int64_t billed = 0;
		// What the search reads relative to: the first start it can use, reduced. Every point it
		// holds is relative to it (nav-mesh-variable-resolution.md 4.13), each goal in goalsFrom.
		Vec2i64				 origin;
		std::vector<Vec2i64> goalsFrom;
		// Where the ends stand: for each start and goal still in the search, its index in args
		// and its triangle.
		std::vector<StartEnd>	  starts;
		std::vector<std::int32_t> liveStarts;
		std::vector<std::int32_t> liveGoals;
		std::vector<std::int32_t> goalTris;
		// With seeds or every goal, a goal was left out for lying past what one search reaches with
		// a period.
		bool beyondReach = false;
		// The least a walk to one of those could cost, when only the nearest goal is wanted: one
		// that costs more may not be the nearest's.
		double beyondCost = std::numeric_limits<double>::infinity();
		// The goal-side phase while it runs, then the search from the start; or the search from
		// several starts or to every goal, kept once it has found some for the walks to them.
		std::unique_ptr<Sweep<false>> phase;
		std::unique_ptr<Sweep<false>> forward;
		std::unique_ptr<Sweep<true>>  several;
		std::int32_t				  start = -1; // the answer's, in args.seeds
		std::vector<GoalCost>		  goalCosts; // args.everyGoal: by args.goals
		std::int64_t		   phaseExpanded = 0; // a phase given up
		std::int64_t		   phasePeak	 = 0;
		std::int64_t		   sideWork		 = 0; // of `several`, once it has ended

		void end(SearchProgress how, PathStop stop) {
			progress	= how;
			answer.stop = stop;
		}

		Ends forwardEnds() const {
			Ends ends{starts, {}, goalTris, beyondCost};
			for (const std::int32_t g : liveGoals) {
				ends.goals.push_back(goalsFrom[static_cast<std::size_t>(g)]);
			}
			return ends;
		}

		// No goal reached: nothing leads to one, or the search gave up on some way or goal.
		PathStop stopShort(bool limited) const { return limited || beyondReach ? PathStop::LimitReached : PathStop::NoPath; }

		void begin(const NavView& meshIn) {
			begun						= true;
			const SearchBelief& belief	= args.belief;
			auto				touch	= [&](std::int32_t t) { touched.add(t); };
			const std::int64_t	period	= meshIn.periodMm;
			const SearchStart	single{args.start};
			const std::span<const SearchStart> given = args.seeds ? std::span<const SearchStart>(*args.seeds) : std::span<const SearchStart>(&single, 1);
			const bool						   severalSweep = given.size() > 1 || args.everyGoal;
			goalCosts.assign(args.everyGoal ? args.goals.size() : 0, {PathStop::NoPath});
			if (given.empty()) {
				end(SearchProgress::Exhausted, PathStop::NoPath);
				return;
			}
			origin = reduce(given.front().at, period);
			// An end on a face this belief cannot cross (a start inside a wall the agent knows
			// blocks) has no path: without this, A* could exit a blocked start through a floor
			// neighbor and "escape" a wall.
			bool onMesh = false;
			bool apart	= false;
			for (std::size_t i = 0; i < given.size(); ++i) {
				const SearchStart& from = given[i];
				if (!std::isfinite(from.cost)) {
					continue;
				}
				const Vec2i64	   at	= reduce(from.at, period);
				const NavView	   here = meshIn.from(at);
				const std::int32_t tri	= standOn(here, here.locate(at), Vec2i64{0, 0}, belief, touch);
				onMesh					= onMesh || tri >= 0;
				if (tri < 0 || !traversable(here, tri, belief)) {
					continue;
				}
				if (starts.empty()) {
					origin = at;
				}
				// With a period a walk stays within a quarter of it of the origin, so of a start
				// that lies off the origin it may take what is left.
				StartEnd start{relative(from.at, origin, period), tri, from.cost, args.maxCost};
				if (period != 0) {
					const double left = static_cast<double>(period / 4 - 1) - distanceD(Vec2d{}, toD(start.at));
					apart			  = apart || left < 0.0;
					start.cap		  = std::min(start.cap, from.cost + left);
				}
				starts.push_back(start);
				liveStarts.push_back(static_cast<std::int32_t>(i));
			}
			assert(!apart && "SearchState: starts farther apart than one search reaches with a period");
			if (apart) {
				goalCosts.assign(goalCosts.size(), {PathStop::LimitReached});
				end(SearchProgress::Exhausted, PathStop::LimitReached);
				return;
			}
			const NavView mesh = meshIn.from(origin);
			// No walk within the cap reaches a goal farther than it in a straight line.
			double farthest = static_cast<double>(period / 4 - 1);
			if (!severalSweep) {
				farthest = std::min(farthest, args.maxCost - given.front().cost);
			}
			bool goalBeyond = false;
			for (std::size_t g = 0; g < args.goals.size(); ++g) {
				goalsFrom.push_back(relative(args.goals[g], origin, period));
				if (period != 0 && distanceD(Vec2d{}, toD(goalsFrom.back())) > farthest + 1.0) {
					goalBeyond = true;
					for (const StartEnd& start : starts) {
						if (args.everyGoal) {
							goalCosts[g].stop = PathStop::LimitReached;
						} else {
							// From the start itself: the short way round can be the other way than the origin's.
							const Vec2i64 away = relative(args.goals[g], origin + start.at, period);
							beyondCost		   = std::min(beyondCost, start.cost + distanceD(Vec2d{}, toD(away)));
						}
					}
					continue;
				}
				const std::int32_t tri = standOn(mesh, mesh.locate(reduce(args.goals[g], period)), goalsFrom.back(), belief, touch);
				if (tri >= 0 && traversable(mesh, tri, belief)) {
					liveGoals.push_back(static_cast<std::int32_t>(g));
					goalTris.push_back(tri);
				}
			}
			beyondReach = (args.seeds || args.everyGoal) && goalBeyond && !starts.empty();
			if (starts.empty() || liveGoals.empty()) {
				end(SearchProgress::Exhausted, stopShort(!severalSweep && goalBeyond && liveGoals.empty() && onMesh));
				return;
			}
			if (severalSweep) {
				several = std::make_unique<Sweep<true>>(mesh, forwardEnds(), args.agentRadiusMm, belief, touched, args.everyGoal);
				return;
			}
			if (liveGoals.size() == 1 && goalTris[0] == starts[0].tri) {
				const Vec2i64& to	= goalsFrom[static_cast<std::size_t>(liveGoals[0])];
				const double   cost = starts[0].cost + distanceD(Vec2d{}, toD(to));
				if (cost > starts[0].cap + 1.0) {
					end(SearchProgress::Exhausted, PathStop::LimitReached);
					return;
				}
				end(SearchProgress::Found, PathStop::Found);
				goal			 = liveGoals[0];
				start			 = 0;
				answer.reachable = true;
				answer.points	 = {origin, origin + to};
				answer.cost		 = cost;
				return;
			}
			if (liveGoals.size() == 1 && args.goalSidePhase > 0) {
				StartEnd from = starts[0];
				from.at		  = goalsFrom[static_cast<std::size_t>(liveGoals[0])];
				from.tri	  = goalTris[0];
				phase		  = std::make_unique<Sweep<false>>(mesh, Ends{{from}, {Vec2i64{0, 0}}, {starts[0].tri}}, args.agentRadiusMm, belief, touched);
			} else {
				forward = std::make_unique<Sweep<false>>(mesh, forwardEnds(), args.agentRadiusMm, belief, touched);
			}
		}

		// Work units done: every expansion, everything the wall gate asked, and the side work.
		std::int64_t done() const { return expanded() * kWorkPerExpansion + clearance.work() + (several != nullptr ? several->sideWork : sideWork); }

		void bill(std::int64_t grant) { billed = std::min(done(), billed + grant + kWorkPerExpansion); }

		void count(PathResult& result) const {
			result.work				 = static_cast<std::uint32_t>(billed / kWorkPerExpansion);
			result.clearanceSearches = clearance.searches;
			result.clearanceReads = clearance.reads;
			result.clearanceLookups = clearance.lookups;
		}

		void finish(Sweep<false>& sweep, SearchProgress how, bool fromGoal) {
			answer.nodesExpanded = phaseExpanded + sweep.nodesExpanded;
			answer.peakOpenSet	 = std::max(phasePeak, sweep.peakOpenSet);
			if (how == SearchProgress::Found) {
				end(how, PathStop::Found);
				answer.cost		 = sweep.answer(answer.points);
				answer.reachable = true;
				for (Vec2i64& point : answer.points) {
					point = point + origin;
				}
				if (fromGoal) {
					std::reverse(answer.points.begin(), answer.points.end());
					goal = liveGoals[0];
				} else {
					goal = liveGoals[static_cast<std::size_t>(sweep.answerGoal())];
				}
				start = 0;
			} else {
				// Every corridor tried and none reaches, unless the cost cap left some untried.
				end(how, stopShort(sweep.limited));
			}
			phase.reset();
			forward.reset();
		}

		// The goals answered so far into goalCosts.
		void readGoalCosts() {
			for (std::size_t k = 0; k < liveGoals.size() && args.everyGoal; ++k) {
				goalCosts[static_cast<std::size_t>(liveGoals[k])] =
					several->answered(k)
						? GoalCost{PathStop::Found, several->costTo(k), liveStarts[static_cast<std::size_t>(several->startTo(k))]}
						: GoalCost{progress == SearchProgress::Running || several->limited ? PathStop::LimitReached : PathStop::NoPath};
			}
		}

		void finishSeveral(SearchProgress how) {
			answer.nodesExpanded = several->nodesExpanded;
			answer.peakOpenSet	 = several->peakOpenSet;
			sideWork			 = several->sideWork;
			progress			 = how;
			std::int32_t nearest = how == SearchProgress::Found && !args.everyGoal ? several->answerGoal() : -1;
			if (args.everyGoal) {
				readGoalCosts();
				for (std::size_t k = 0; k < liveGoals.size(); ++k) {
					const auto rank = [&](std::size_t of) { return std::pair(several->costTo(of), several->startTo(of)); };
					if (several->answered(k) && (nearest < 0 || rank(k) < rank(static_cast<std::size_t>(nearest)))) {
						nearest = static_cast<std::int32_t>(k);
					}
				}
			}
			if (nearest < 0) {
				end(SearchProgress::Exhausted, stopShort(several->limited));
				several.reset();
				return;
			}
			end(SearchProgress::Found, PathStop::Found);
			goal			 = liveGoals[static_cast<std::size_t>(nearest)];
			answer.reachable = true;
			if (args.everyGoal) {
				answer.cost = several->walkTo(static_cast<std::size_t>(nearest), answer.points);
				start		= liveStarts[static_cast<std::size_t>(several->startTo(static_cast<std::size_t>(nearest)))];
			} else {
				answer.cost = several->answer(answer.points);
				start		= liveStarts[static_cast<std::size_t>(several->answerStart())];
				several.reset();
			}
			for (Vec2i64& point : answer.points) {
				point = point + origin;
			}
		}

		std::vector<Vec2i64> walkTo(std::int32_t to) {
			const auto live = std::find(liveGoals.begin(), liveGoals.end(), to);
			if (several == nullptr || !args.everyGoal || live == liveGoals.end() || !several->answered(static_cast<std::size_t>(live - liveGoals.begin()))) {
				return to >= 0 && to == goal ? answer.points : std::vector<Vec2i64>{};
			}
			std::vector<Vec2i64> out;
			several->walkTo(static_cast<std::size_t>(live - liveGoals.begin()), out);
			for (Vec2i64& point : out) {
				point = point + origin;
			}
			return out;
		}

		SearchProgress step(const NavView& meshIn, std::uint32_t n) {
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
			const NavView mesh = meshIn.from(origin);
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
				forward = std::make_unique<Sweep<false>>(mesh, forwardEnds(), args.agentRadiusMm, args.belief, touched);
			}
			constexpr std::int64_t kNoCap = std::numeric_limits<std::int64_t>::max();
			if (several != nullptr) {
				const SearchProgress how = several->step(mesh, stars, clearance, left, kNoCap);
				if (how != SearchProgress::Running) {
					finishSeveral(how);
				} else {
					readGoalCosts();
				}
			} else {
				const SearchProgress how = forward->step(mesh, stars, clearance, left, kNoCap);
				if (how != SearchProgress::Running) {
					finish(*forward, how, false);
				}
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
			return phaseExpanded + (phase != nullptr ? phase->nodesExpanded : 0) + (forward != nullptr ? forward->nodesExpanded : 0) +
				   (several != nullptr ? several->nodesExpanded : 0);
		}
	};

	SearchState::SearchState(SearchArgs args) : impl(std::make_unique<Impl>(std::move(args))) {}
	SearchState::SearchState(SearchState&&) noexcept			= default;
	SearchState& SearchState::operator=(SearchState&&) noexcept = default;
	SearchState::~SearchState()									= default;

	SearchProgress SearchState::step(const NavView& mesh, std::uint32_t expansions) {
		return impl->step(mesh.resolved(), expansions);
	}

	SearchProgress SearchState::progress() const {
		return impl->progress;
	}

	PathResult SearchState::result() const {
		if (impl->progress != SearchProgress::Running) {
			return impl->answer;
		}
		PathResult stopped;
		stopped.stop		  = PathStop::LimitReached;
		stopped.nodesExpanded = impl->expanded();
		impl->count(stopped);
		stopped.peakOpenSet	  = std::max({impl->phasePeak, impl->phase != nullptr ? impl->phase->peakOpenSet : 0, impl->forward != nullptr ? impl->forward->peakOpenSet : 0,
										  impl->several != nullptr ? impl->several->peakOpenSet : 0});
		return stopped;
	}

	std::int32_t SearchState::goalIndex() const {
		return impl->progress == SearchProgress::Found ? impl->goal : -1;
	}

	std::int32_t SearchState::startIndex() const {
		return impl->progress == SearchProgress::Found ? impl->start : -1;
	}

	std::span<const GoalCost> SearchState::goalCosts() const {
		return impl->goalCosts;
	}

	std::vector<Vec2i64> SearchState::walkTo(std::int32_t goal) {
		return impl->walkTo(goal);
	}

	std::int64_t SearchState::expansions() const {
		return impl->expanded();
	}

	std::int64_t SearchState::work() const {
		return impl->billed / kWorkPerExpansion;
	}

	std::span<const std::int32_t> SearchState::touchedTriangles() const {
		return impl->touched.ids;
	}

	bool SearchState::touches(std::int32_t triangle) const {
		return impl->touched.has(triangle);
	}

	void SearchState::restart() {
		impl = std::make_unique<Impl>(std::move(impl->args));
	}

	const SearchArgs& SearchState::args() const {
		return impl->args;
	}

	PathResult pathThrough(const NavView& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief, const PathLimits& limits) {
		const NavView view = mesh.resolved();
		assert(view.widthsCurrent() && "pathThrough: corridor widths lag behind a patch");
		if (!view.widthsCurrent()) {
			return {}; // stale widths could route a disc through a gap it does not fit
		}
		SearchBelief held = copyBelief(belief);
		// A goal in another connected component costs no search. Sound for every disc and
		// belief: labels read every wall open. Labels describe the whole mesh, so this
		// belongs to a call that answers at once, never to a SearchState that carries on
		// across patches.
		const MeshComponents* components = view.components();
		if (components != nullptr) {
			auto			   ignore	= [](std::int32_t) {};
			const std::int64_t period	= view.periodMm;
			const NavView	   from		= view.from(start);
			const std::int32_t startTri = standOn(from, view.locate(reduce(start, period)), Vec2i64{0, 0}, held, ignore);
			const std::int32_t goalTri	= standOn(from, view.locate(reduce(goal, period)), relative(goal, from.origin, period), held, ignore);
			if (startTri >= 0 && goalTri >= 0 && startTri != goalTri && traversable(view, startTri, held) && traversable(view, goalTri, held) &&
				!components->sameComponent(startTri, goalTri)) {
				return {};
			}
		}
		SearchState search({start, {goal}, agentRadiusMm, std::move(held), limits.maxCost, 0});
		search.step(view, limits.maxWork == 0 ? kRunToEnd : limits.maxWork);
		return search.result();
	}
	PathResult pathThrough(const NavMesh& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief, const PathLimits& limits) {
		return pathThrough(navView(mesh), start, goal, agentRadiusMm, belief, limits);
	}

} // namespace geometry::nav
