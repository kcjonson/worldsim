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
			// agent also knows a door through it on this very face. A group's face is seen
			// when any blocker in the group is; a group tag the mesh has no list for is seen,
			// so a lost list never opens a way.
			bool known = false;
			if (isBlockerGroupTag(t.faceBlocker)) {
				const std::vector<std::int64_t>* group = mesh.blockerGroup(t.faceBlocker);
				assert(group != nullptr);
				known = group == nullptr || std::any_of(group->begin(), group->end(), [&belief](std::int64_t blocker) {
							return knowsSegment(belief, static_cast<std::uint64_t>(blocker));
						});
			} else {
				known = knowsSegment(belief, static_cast<std::uint64_t>(t.faceBlocker));
			}
			if (!known) {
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

			void add(std::int32_t t) {
				if (seen.find(t) == nullptr) {
					seen.insert(t, 1);
					ids.push_back(t);
				}
			}
			bool has(std::int32_t t) const { return seen.find(t) != nullptr; }
		};

		// The corridor width against what one search's belief blocks: the stored width's
		// common-knowledge obstacles and the mesh edge, and the walls the belief holds. The
		// stored width leaves walls out, so a gap between two walls narrower than the disc is
		// refused here. Each width search is capped at the room asked for, so it reads only
		// triangles within that distance of the apex; every triangle it reads is touched, so a
		// patch there restarts the search, and is counted once per width search as work.
		struct BeliefClearance {
			std::vector<std::pair<std::int32_t, bool>> answered; // this width search's reads and what they said
			std::vector<std::int32_t>				   visited;	 // this width search's triangles entered
			std::vector<std::int32_t>				   seen;	 // a flood's triangles
			std::vector<corridor::Segment>			   near;	 // a flood's obstacle edges
			std::int64_t							   searches = 0;
			std::int64_t							   reads	= 0;

			// The belief can block a wall: the truth, or a belief holding some wall. Otherwise its
			// widths are the stored ones.
			static bool holdsWalls(const SearchBelief& belief) { return belief.truth || !belief.knownSegments.empty(); }

			auto blockedFor(const NavView& mesh, const SearchBelief& belief, Touched& touched) {
				return [&mesh, &belief, &touched, this](std::int32_t t) {
					for (const auto& [id, answer] : answered) {
						if (id == t) {
							return answer;
						}
					}
					++reads;
					touched.add(t);
					const bool answer = !traversable(mesh, t, belief);
					answered.emplace_back(t, answer);
					return answer;
				};
			}

			// Whether the edge pair at `apex` of `tri` admits a disc of diameter `room`. The stored
			// width answers when it refuses, or admits for a belief holding no wall; else a width
			// search against the belief, where a free apex (one no believed obstacle edge ends at)
			// still admits when the chord toward its nearest obstacle has room (CorridorWidth.h).
			// With `toward`, a refused pair is always measured, and `toward` is set to the
			// direction of its neck from the apex.
			bool admits(const NavView& mesh, std::int32_t tri, int apex, std::int64_t room, const SearchBelief& belief, Touched& touched,
						Vec2i64* toward = nullptr) {
				if (room <= 0) {
					return true;
				}
				const NavTriangle& t		  = mesh.triangle(tri);
				const bool		   storedFits = t.edgePairWidthMm[static_cast<std::size_t>(apex)] >= room;
				if (storedFits && !holdsWalls(belief)) {
					return true;
				}
				if (!storedFits && toward == nullptr) {
					return false;
				}
				++searches;
				answered.clear();
				visited.clear();
				auto blocked	= blockedFor(mesh, belief, touched);
				auto firstVisit = [this](std::int32_t u) {
					if (std::find(visited.begin(), visited.end(), u) != visited.end()) {
						return false;
					}
					visited.push_back(u);
					return true;
				};
				corridor::Nearest nearest{};
				if (corridor::widthAt(mesh, blocked, firstVisit, tri, apex, room, &nearest) >= room) {
					return true;
				}
				const std::uint32_t apexVertex = t.v[static_cast<std::size_t>(apex)];
				if (storedFits && !corridor::endsObstacleEdge(mesh, blocked, tri, apexVertex) &&
					corridor::freeApexHasRoom(mesh, blocked, tri, apex, nearest, room, seen, near)) {
					return true;
				}
				if (toward != nullptr) {
					*toward = corridor::towardNearest(mesh.vertex(apexVertex), nearest);
				}
				return false;
			}

			// Whether a walker at `point` in `tri` passes edge e (leaving by it, or arriving by it):
			// both pairs the edge makes, each a neck from its apex, and the point must not lie
			// beyond a neck too narrow for `room` on the side of the triangle's third corner.
			bool edgeAdmitsPoint(const NavView& mesh, std::int32_t tri, int e, const Vec2i64& point, std::int64_t room, const SearchBelief& belief,
								 Touched& touched) {
				const NavTriangle& t	 = mesh.triangle(tri);
				const Vec2i64&	   third = mesh.vertex(t.v[static_cast<std::size_t>((e + 2) % 3)]);
				for (const int apex : {e, (e + 1) % 3}) {
					Vec2i64 toward;
					if (admits(mesh, tri, apex, room, belief, touched, &toward)) {
						continue;
					}
					const Vec2i64& c		= mesh.vertex(t.v[static_cast<std::size_t>(apex)]);
					const int	   thirdSide = cross(toward, third - c).sign();
					if (thirdSide != 0 && cross(toward, point - c).sign() == thirdSide) {
						return false;
					}
				}
				return true;
			}

			// Whether a walk from p to q inside `tri` passes it: no neck too narrow for `room`
			// has them strictly on its two sides.
			bool walkInsideAdmits(const NavView& mesh, std::int32_t tri, const Vec2i64& p, const Vec2i64& q, std::int64_t room, const SearchBelief& belief,
								  Touched& touched) {
				const NavTriangle& t = mesh.triangle(tri);
				for (int apex = 0; apex < 3; ++apex) {
					Vec2i64 toward;
					if (admits(mesh, tri, apex, room, belief, touched, &toward)) {
						continue;
					}
					const Vec2i64& c = mesh.vertex(t.v[static_cast<std::size_t>(apex)]);
					if (cross(toward, p - c).sign() * cross(toward, q - c).sign() < 0) {
						return false;
					}
				}
				return true;
			}

			// The distance from p, standing in `tri`, to the nearest obstacle edge this belief
			// holds, floored to mm, when nearer than `reach`; else reach.
			std::int64_t roomAround(const NavView& mesh, std::int32_t tri, const Vec2i64& p, std::int64_t reach, const SearchBelief& belief, Touched& touched) {
				answered.clear();
				auto		 blocked = blockedFor(mesh, belief, touched);
				std::int64_t out	 = reach;
				corridor::obstacleEdgesNear(mesh, blocked, tri, p, reach, seen, near);
				for (const corridor::Segment& edge : near) {
					out = std::min(out, corridor::floorDistancePointToSegment(p, edge.a, edge.b));
				}
				return out;
			}
		};

		// A start inside a gap narrower than his disc (he was pushed into it, or walls went up
		// round him): the nearest obstacle his belief holds is closer than his radius, and none of
		// his triangle's edge pairs fits his disc. `room` is twice that distance. The squeeze is
		// his triangle and those joined to it, through steps the room fits, whose edge pairs all
		// refuse his disc, and the first triangles past them with a pair his disc fits (where he
		// leaves the gap); every pair of theirs is gated at the room, so he walks out of the gap
		// the way he fits as he stands, and is held to his disc beyond. Empty, room 0, for any
		// other start: one beside a single wall, or in a pocket behind a narrow way, is held to
		// his disc.
		struct Squeeze {
			std::int64_t										   room = 0;
			IncrementalHashMap<std::int32_t, std::uint8_t, IdHash> triangles;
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
		};

		inline Funnel funnelAt(const Vec2d& p, std::int32_t state) {
			return {p, p, p, 0.0, state, state, state};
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
		// Each end's room is the disc diameter its own triangle's necks are gated at: the disc's,
		// or a squeezed start's (Squeeze).
		struct Ends {
			Vec2i64					  start;
			std::int32_t			  startTri = -1;
			std::vector<Vec2i64>	  goals;
			std::vector<std::int32_t> goalTris;
			std::int64_t			  startRoom = 0;
			std::vector<std::int64_t> goalRooms;
		};

		// One A* from a start toward its goals, run a slice at a time (see SearchState).
		//
		// Search state is (triangle, entry-edge): the squeeze the agent must clear to
		// LEAVE a triangle depends on which edge it ENTERED by (Demyen edge-pair width
		// keyed by the apex shared by the entry and exit edges), so the same triangle is
		// distinct per entry edge. entry == 3 is the start triangle, which has no entry edge:
		// its exits are judged against the start point instead (the walker crosses a pair's
		// neck only from its far side), as a goal's triangle is against the goal. At most 4
		// states per triangle.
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
		class Sweep {
		  public:
			Sweep(const NavView& mesh, Ends endsIn, std::int64_t agentRadiusMm, const SearchBelief& beliefIn, const Squeeze& squeezeIn, double maxCost,
				  Touched& touchedIn)
				: ends(std::move(endsIn)), belief(beliefIn), squeeze(squeezeIn), touched(touchedIn) {
				diameterMm = discDiameterMm(agentRadiusMm);
				radius	   = static_cast<double>(agentRadiusMm);
				// Scores are bounds on unrounded walks and a cost is the rounded walk's, so the
				// cap takes a millimetre's slack: a walk costing the cap to within rounding is kept.
				costCap = maxCost + 1.0;
				startD = toD(ends.start);
				for (const Vec2i64& g : ends.goals) {
					goalsD.push_back(toD(g));
				}
				goalsShareTriangle = std::all_of(ends.goalTris.begin(), ends.goalTris.end(), [&](std::int32_t t) { return t == ends.goalTris.front(); });

				const std::int32_t startState = stateId(ends.startTri, kStartEntry);
				Label			   first;
				first.funnel = funnelAt(startD, 0);
				first.entry	 = {startD, startD, 0};
				first.best	 = score(first.funnel, first.entry);
				first.state	 = startState;
				labels.push_back(first);
				StateLabels held;
				held.ids[0] = 0;
				held.count	= 1;
				heldMap.insert(startState, held);
				open.push({first.best, nearest(startD), tieOf(mesh, mesh.triangle(ends.startTri), ends.start + ends.start, startD), 0});
				peakOpenSet = static_cast<std::int64_t>(open.size());
			}

			// Work until `budget` units are spent (an expansion kClearanceReadsPerExpansion of
			// them, a clearance read one) or `expansionCap` labels are closed, then Running; a
			// pop that expands nothing (a goal tried at its exact walk) is still made at the
			// limit, so the same labels pop in the same order however the work is sliced.
			SearchProgress step(const NavView& mesh, StarMemo& stars, BeliefClearance& clearance, std::int64_t budget, std::int64_t expansionCap);

			// The answer's walk (Found): its points into `out`, and its length.
			double answer(std::vector<Vec2i64>& out) {
				return walkCorridor(goalLabel, labels[static_cast<std::size_t>(goalLabel)].goal, out);
			}
			std::int32_t answerGoal() const { return labels[static_cast<std::size_t>(goalLabel)].goal; }

			std::int64_t nodesExpanded = 0; // labels popped and closed (each expanded once)
			std::int64_t peakOpenSet   = 0;
			bool		 limited	   = false; // a corridor was left untried for the cost cap

		  private:
			static constexpr int kStartEntry = 3;
			static std::int32_t	 stateId(std::int32_t tri, int entry) { return tri * 4 + entry; }

			std::uint64_t tieOf(const NavView& mesh, const NavTriangle& t, const Vec2i64& entry, const Vec2d& apex) const {
				const Vec2i64 corners = cornerSum(mesh, t);
				std::uint64_t key	  = mixKey(static_cast<std::uint64_t>(corners.x), static_cast<std::uint64_t>(corners.y));
				key					  = mixKey(mixKey(key, static_cast<std::uint64_t>(entry.x)), static_cast<std::uint64_t>(entry.y));
				return mixKey(mixKey(key, std::bit_cast<std::uint64_t>(apex.x)), std::bit_cast<std::uint64_t>(apex.y));
			}

			double score(const Funnel& f, const Portal& portal) const {
				double best = walkVia(f, portal, goalsD[0]);
				for (std::size_t k = 1; k < goalsD.size(); ++k) {
					best = std::min(best, walkVia(f, portal, goalsD[k]));
				}
				return best;
			}

			double nearest(const Vec2d& p) const {
				double best = distanceD(p, goalsD[0]);
				for (std::size_t k = 1; k < goalsD.size(); ++k) {
					best = std::min(best, distanceD(p, goalsD[k]));
				}
				return best;
			}

			bool holdsGoal(std::int32_t tri) const { return std::find(ends.goalTris.begin(), ends.goalTris.end(), tri) != ends.goalTris.end(); }

			// The room a pair is gated at: a squeezed start's where it walks out, else the disc's.
			std::int64_t roomAt(std::int32_t tri) const { return squeeze.triangles.find(tri) != nullptr ? squeeze.room : diameterMm; }

			// Whether a corridor in state `s`, in goal k's triangle, may end at goal k: arriving by
			// its entry edge (or walking from the start inside the start's triangle), no neck too
			// narrow for the goal's room lies between. Kept per state and goal.
			bool endsAt(const NavView& mesh, BeliefClearance& clearance, std::int32_t s, std::size_t k) {
				const std::uint64_t key = static_cast<std::uint64_t>(s) * ends.goals.size() + k;
				if (const std::uint8_t* known = goalEntries.find(key)) {
					return *known != 0;
				}
				const std::int32_t ti	 = s / 4;
				const int		   entry = s % 4;
				const bool		   arrives = entry == kStartEntry
											   ? clearance.walkInsideAdmits(mesh, ti, ends.start, ends.goals[k], std::min(ends.startRoom, ends.goalRooms[k]), belief, touched)
											   : clearance.edgeAdmitsPoint(mesh, ti, entry, ends.goals[k], ends.goalRooms[k], belief, touched);
				goalEntries.insert(key, arrives ? 1 : 0);
				return arrives;
			}

			bool endsAtSome(const NavView& mesh, BeliefClearance& clearance, std::int32_t s) {
				for (std::size_t k = 0; k < ends.goalTris.size(); ++k) {
					if (ends.goalTris[k] == s / 4 && endsAt(mesh, clearance, s, k)) {
						return true;
					}
				}
				return false;
			}

			// Expands no neighbour when popped: a goal's walk already pulled exactly, or a
			// corridor in the triangle every goal is in that may end at one.
			bool expandsNothing(const NavView& mesh, BeliefClearance& clearance, const Label& label) {
				return label.exact || (goalsShareTriangle && holdsGoal(label.state / 4) && endsAtSome(mesh, clearance, label.state));
			}

			const StateLabels* heldAt(std::int32_t key) const { return heldMap.find(key); }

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

			Ends				 ends;
			const SearchBelief&	 belief;
			const Squeeze&		 squeeze;
			Touched&			 touched;
			std::int64_t		 diameterMm	  = 0;
			double				 radius		  = 0.0;
			double				 costCap	  = 0.0;
			Vec2d				 startD;
			std::vector<Vec2d>	 goalsD;
			bool				 goalsShareTriangle = true;
			std::int32_t		 goalLabel			= -1;

			std::vector<Label>												 labels;
			std::priority_queue<Node, std::vector<Node>, NodeWorse>			 open;
			IncrementalHashMap<std::int32_t, StateLabels, IdHash>  heldMap; // by state
			IncrementalHashMap<std::uint32_t, std::uint8_t, IdHash> fanTouched;
			IncrementalHashMap<std::uint64_t, std::uint8_t, IdHash> goalEntries; // by state and goal: endsAt's answers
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
		// portal: one pulled in from both ends can shrink to a point.
		void Sweep::advance(std::int32_t li, Funnel& funnel, const Portal& step, const Vec2d& a, const Vec2d& b) {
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
			if (area2(a, b, bound) >= 0.0 && area2(a, b, funnel.apex) >= 0.0) {
				pull(funnel, replay, nullptr);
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
			funnel.length += distanceD(funnel.apex, bound);
			funnel.apex		 = bound;
			funnel.left		 = bound;
			funnel.right	 = bound;
			funnel.apexFrom	 = from;
			funnel.leftFrom	 = from;
			funnel.rightFrom = from;
			pull(funnel, replay, nullptr);
		}

		// The string-pull of label li's corridor to goal `goal`, every portal from the start:
		// its points into `points`, and its length.
		double Sweep::walkCorridor(std::int32_t li, std::int32_t goal, std::vector<Vec2i64>& out) {
			const Vec2d goalD = goalsD[static_cast<std::size_t>(goal)];
			replay.clear();
			for (std::int32_t at = li; at >= 0; at = labels[static_cast<std::size_t>(at)].cameFrom) {
				const Label& label = labels[static_cast<std::size_t>(at)];
				if (label.cameFrom >= 0) {
					replay.push_back(label.entry);
				}
			}
			std::reverse(replay.begin(), replay.end());
			replay.push_back({goalD, goalD, -1});
			out.assign(1, ends.start);
			Funnel taut = funnelAt(startD, -1);
			pull(taut, replay, &out);
			appendTaut(out, ends.goals[static_cast<std::size_t>(goal)]);
			return lengthTo(taut, goalD);
		}

		SearchProgress Sweep::step(const NavView& mesh, StarMemo& stars, BeliefClearance& clearance, std::int64_t budget, std::int64_t expansionCap) {
			const auto		   spent  = [&] { return nodesExpanded * kClearanceReadsPerExpansion + clearance.reads; };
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
				if ((spent() - before >= budget || nodesExpanded >= expansionCap) && !expandsNothing(mesh, clearance, labels[static_cast<std::size_t>(li)])) {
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
				if (holdsGoal(ti) && endsAtSome(mesh, clearance, s)) {
					// The score is a bound; the corridor's taut length to a goal is exact. Only a
					// label whose exact length is still the least in the open set is accepted.
					if (labels[static_cast<std::size_t>(li)].exact) {
						goalLabel = li;
						return SearchProgress::Found;
					}
					std::int32_t pick	= -1;
					double		 length = 0.0;
					for (std::size_t k = 0; k < ends.goalTris.size(); ++k) {
						if (ends.goalTris[k] == ti && endsAt(mesh, clearance, s, k)) {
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
					// pair meeting at their shared apex. Here the stored width, the cheap part;
					// the walls the belief holds, and the start's exits, are judged once the
					// step has outlived the cheaper discards below.
					const int apex = entry != kStartEntry ? apexVertexOfEdgePair(entry, e) : -1;
					if (apex >= 0 && !widthAdmits(tri, apex, roomAt(ti))) {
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
					const PortalSpan   span	 = portalSpan(mesh, ti, e, radius, cornerAt);
					const Portal	   step{span.left, span.right, label};
					Funnel			   next = funnel;
					advance(li, next, step, toD(mesh.vertex(tri.v[e])), toD(mesh.vertex(tri.v[(e + 1) % 3])));
					// Width gate (walls, and the start's exits): the squeeze measured against what
					// this belief blocks, walls included, where the stored width admits the disc;
					// out of the start's triangle, against the start point.
					auto passes = [&] {
						return apex < 0 ? clearance.edgeAdmitsPoint(mesh, ti, e, ends.start, ends.startRoom, belief, touched)
										: clearance.admits(mesh, ti, apex, roomAt(ti), belief, touched);
					};
					const double score = this->score(next, step);
					if (score > costCap) {
						limited = limited || passes();
						continue;
					}
					std::int32_t				slot   = -1; // the label this corridor takes over, if any
					bool						beaten = false;
					const std::array<double, 3> reach  = held.count > 0 ? reachOf(next, step) : std::array<double, 3>{};
					// The discards that cost no width search first, so none is run for a step thrown
					// away: beaten by a corridor the state holds (before this one retires any), or
					// the state full with nothing this one may take over.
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
						Label&						other	   = labels[static_cast<std::size_t>(held.ids[static_cast<std::size_t>(k)])];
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
					Label fresh;
					fresh.funnel   = next;
					fresh.entry	   = step;
					fresh.best	   = score;
					fresh.state	   = ns;
					fresh.cameFrom = li;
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
					open.push({score, nearest((step.left + step.right) * 0.5), tieOf(mesh, mesh.triangle(nb), edgeSum(mesh, tri, e), next.apex), slot});
					const std::int64_t sz = static_cast<std::int64_t>(open.size());
					if (sz > peakOpenSet) {
						peakOpenSet = sz;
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
		const NavView	   mesh = meshIn.resolved();
		const std::int32_t tri	= standOn(mesh, mesh.locate(p), p, belief, [](std::int32_t) {});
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
		Squeeze			squeeze;
		// Work units charged to step's callers (an expansion kClearanceReadsPerExpansion of
		// them, a clearance read one). A step is charged at most its grant and one expansion;
		// what its last expansion read past that is charged to the steps after it.
		std::int64_t billed = 0;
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

		std::int64_t diameter() const { return discDiameterMm(args.agentRadiusMm); }
		std::int64_t startRoom() const { return squeeze.room > 0 ? squeeze.room : diameter(); }

		Ends forwardEnds() const {
			Ends ends{args.start, startTri, {}, goalTris, startRoom(), {}};
			for (const std::int32_t g : liveGoals) {
				ends.goals.push_back(args.goals[static_cast<std::size_t>(g)]);
				ends.goalRooms.push_back(diameter());
			}
			return ends;
		}

		// The squeeze round a start inside a gap narrower than his disc (Squeeze).
		void squeezeStart(const NavView& mesh) {
			const std::int64_t radius = args.agentRadiusMm;
			if (radius <= 0) {
				return;
			}
			const SearchBelief& belief	= args.belief;
			const std::int64_t	nearest = clearance.roomAround(mesh, startTri, args.start, radius, belief, touched);
			const std::int64_t	disc	= diameter();
			auto				narrow	= [&](std::int32_t t) {
				 for (int apex = 0; apex < 3; ++apex) {
					 if (clearance.admits(mesh, t, apex, disc, belief, touched)) {
						 return false;
					 }
				 }
				 return true;
			};
			if (nearest >= radius || !narrow(startTri)) {
				return;
			}
			squeeze.room = 2 * nearest;
			squeeze.triangles.insert(startTri, 1);
			std::vector<std::int32_t> queue{startTri};
			IncrementalHashMap<std::int32_t, std::uint8_t, IdHash> tried; // triangles judged
			tried.insert(startTri, 1);
			for (std::size_t head = 0; head < queue.size(); ++head) {
				const std::int32_t t   = queue[head];
				const NavTriangle& tri = mesh.triangle(t);
				for (int e = 0; e < 3; ++e) {
					const std::int32_t nb = tri.neighbor[static_cast<std::size_t>(e)];
					if (nb < 0 || tried.find(nb) != nullptr || !traversable(mesh, nb, belief) ||
						(tri.edgeOpening[static_cast<std::size_t>(e)] != kNoOpening && tri.edgeClearWidthMm[static_cast<std::size_t>(e)] < disc)) {
						continue;
					}
					// The room fits across this edge: some pair the edge makes admits it.
					if (!clearance.admits(mesh, t, e, squeeze.room, belief, touched) && !clearance.admits(mesh, t, (e + 1) % 3, squeeze.room, belief, touched)) {
						continue;
					}
					tried.insert(nb, 1);
					squeeze.triangles.insert(nb, 1);
					if (narrow(nb)) {
						queue.push_back(nb);
					}
				}
			}
		}

		void begin(const NavView& mesh) {
			begun						= true;
			const SearchBelief& belief	= args.belief;
			auto				touch	= [&](std::int32_t t) { touched.add(t); };
			// An end on a face this belief cannot cross (a start inside a wall the agent knows
			// blocks) has no path: without this, A* could exit a blocked start through a floor
			// neighbor and "escape" a wall.
			startTri = standOn(mesh, mesh.locate(args.start), args.start, belief, touch);
			for (std::size_t g = 0; g < args.goals.size(); ++g) {
				const std::int32_t tri = standOn(mesh, mesh.locate(args.goals[g]), args.goals[g], belief, touch);
				if (tri >= 0 && traversable(mesh, tri, belief)) {
					liveGoals.push_back(static_cast<std::int32_t>(g));
					goalTris.push_back(tri);
				}
			}
			if (startTri < 0 || !traversable(mesh, startTri, belief) || liveGoals.empty()) {
				end(SearchProgress::Exhausted, PathStop::NoPath);
				return;
			}
			squeezeStart(mesh);
			if (liveGoals.size() == 1 && goalTris[0] == startTri &&
				clearance.walkInsideAdmits(mesh, startTri, args.start, args.goals[static_cast<std::size_t>(liveGoals[0])], std::min(startRoom(), diameter()), belief,
										   touched)) {
				const Vec2i64& to	  = args.goals[static_cast<std::size_t>(liveGoals[0])];
				const double   length = distanceD(toD(args.start), toD(to));
				if (length > args.maxCost + 1.0) {
					end(SearchProgress::Exhausted, PathStop::LimitReached);
					return;
				}
				end(SearchProgress::Found, PathStop::Found);
				goal			 = liveGoals[0];
				answer.reachable = true;
				answer.points	 = {args.start, to};
				answer.cost		 = length;
				return;
			}
			if (liveGoals.size() == 1 && args.goalSidePhase > 0) {
				Ends back{args.goals[static_cast<std::size_t>(liveGoals[0])], goalTris[0], {args.start}, {startTri}, diameter(), {startRoom()}};
				phase = std::make_unique<Sweep>(mesh, std::move(back), args.agentRadiusMm, belief, squeeze, args.maxCost, touched);
			} else {
				forward = std::make_unique<Sweep>(mesh, forwardEnds(), args.agentRadiusMm, belief, squeeze, args.maxCost, touched);
			}
		}

		// Work units done: every expansion and every clearance read.
		std::int64_t done() const { return expanded() * kClearanceReadsPerExpansion + clearance.reads; }

		void bill(std::int64_t grant) { billed = std::min(done(), billed + grant + kClearanceReadsPerExpansion); }

		void count(PathResult& result) const {
			result.work				 = static_cast<std::uint32_t>(billed / kClearanceReadsPerExpansion);
			result.clearanceSearches = clearance.searches;
			result.clearanceReads	 = clearance.reads;
		}

		void finish(Sweep& sweep, SearchProgress how, bool fromGoal) {
			answer.nodesExpanded = phaseExpanded + sweep.nodesExpanded;
			answer.peakOpenSet	 = std::max(phasePeak, sweep.peakOpenSet);
			if (how == SearchProgress::Found) {
				end(how, PathStop::Found);
				answer.cost		 = sweep.answer(answer.points);
				answer.reachable = true;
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

		SearchProgress step(const NavView& mesh, std::uint32_t n) {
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
			const std::int64_t grant = static_cast<std::int64_t>(n) * kClearanceReadsPerExpansion;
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
				forward = std::make_unique<Sweep>(mesh, forwardEnds(), args.agentRadiusMm, args.belief, squeeze, args.maxCost, touched);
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
		stopped.peakOpenSet	  = std::max({impl->phasePeak, impl->phase != nullptr ? impl->phase->peakOpenSet : 0, impl->forward != nullptr ? impl->forward->peakOpenSet : 0});
		return stopped;
	}

	std::int32_t SearchState::goalIndex() const {
		return impl->progress == SearchProgress::Found ? impl->goal : -1;
	}

	std::int64_t SearchState::expansions() const {
		return impl->expanded();
	}

	std::int64_t SearchState::work() const {
		return impl->billed / kClearanceReadsPerExpansion;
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
			const std::int32_t startTri = standOn(view, view.locate(start), start, held, ignore);
			const std::int32_t goalTri	= standOn(view, view.locate(goal), goal, held, ignore);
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
