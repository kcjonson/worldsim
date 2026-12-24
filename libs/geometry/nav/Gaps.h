#pragma once

#include "../core/IncrementalHashMap.h"
#include "NavMesh.h"
#include "PathQuery.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <utility>
#include <vector>

// The gaps too narrow for one search's walker, for PathSearch.h. Internal to geometry.
//
// A gap is the straight line from a corner that sticks out to a spot of another obstacle nearer to it than any beside it,
// when the corner sees that spot and it is less than the walker's width away. A walker who fits where he starts and where
// he ends can go from one to the other exactly when some way there crosses no gap: the ground he fits on comes apart only
// where two obstacles are nearest each other.
//
// Between obstacles that are all corners of the mesh, the stored corridor widths say the same for less: a way across a gap
// turns round some corner whose width is under his. That fails in two places, and there the gaps themselves are found and a
// way is held to the side of each it came in on:
//   - where a search starts and ends, whose triangle no way passes whole;
//   - by a wall face the belief can cross. Its edges are in the mesh and stop nothing, so a gap can lie across triangles
//     whose corners are all wide, and a corner in the open is no side of a gap at all.
//
// Everything is worked out for a triangle when it is first asked about, from the mesh and the belief alone, so the order
// a search asks in changes nothing.

namespace geometry::nav::search {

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

	template <typename View> class Gaps {
	  public:
		using Surface = PathSurface<View>;
		using Spot	  = typename Surface::Spot;

		// Where a gap crosses a triangle. A place on a triangle's edge is the edge's number and how far along it is, 0 to 1,
		// so a corner is its own number.
		struct Crossing {
			std::int32_t gap  = 0;
			double		 low  = 0.0;
			double		 high = 0.0;
		};

		std::int64_t searches = 0;
		std::int64_t reads	  = 0;
		std::int64_t lookups  = 0;

		// Work units done.
		std::int64_t work() const { return reads * kWorkPerClearanceRead + lookups * kWorkPerClearanceLookup; }

		void begin(const Surface& surfaceIn, const SearchBelief& beliefIn, std::int64_t radiusMm, Touched& touchedIn) {
			surface	 = &surfaceIn;
			belief	 = &beliefIn;
			touched	 = &touchedIn;
			radius	 = static_cast<double>(radiusMm);
			diameter = radiusMm > 0 ? 2 * radiusMm : 0;
		}

		// Whether corner i of t is one a disc must keep its radius from: some triangle round it is one this belief can't
		// cross, or it is on the mesh's edge.
		bool isCorner(const View& mesh, std::int32_t t, int i) { return (factsAt(mesh, t, i) & kCorner) != 0; }

		// Whether the walker, having come into t by one of its edges, fits round corner `apex` to the other there. Where the
		// gaps across t are known they say it instead.
		bool fitsRound(const View& mesh, std::int32_t t, int apex) {
			return diameter == 0 || mesh.triangle(t).edgePairWallWidthMm[index(apex)] >= diameter || needsGaps(mesh, t);
		}

		// The gaps that cross t, where they are needed.
		const std::vector<Crossing>& across(const View& mesh, std::int32_t t) {
			if (diameter == 0) {
				return none;
			}
			if (needsGaps(mesh, t)) {
				findNear(mesh, t);
			} else if (atEnds.find(t) == nullptr) {
				return none;
			}
			const std::int32_t* found = crossingsAt.find(t);
			return found == nullptr ? none : crossings[index(*found)];
		}

		// Whether any of `gaps` lies between two places on the edge of a triangle.
		static bool between(const std::vector<Crossing>& gaps, double one, double other) {
			return std::any_of(gaps.begin(), gaps.end(), [&](const Crossing& gap) { return inside(gap, one) != inside(gap, other); });
		}

		// The same for a spot in triangle t and a place on its edge.
		bool between(const View& mesh, std::int32_t t, const std::vector<Crossing>& gaps, const Spot& spot, double place) const {
			return std::any_of(gaps.begin(), gaps.end(), [&](const Crossing& gap) {
				const int side = sideOf(mesh, t, gap, spot);
				return side != 0 && (side > 0) != inside(gap, place);
			});
		}
		bool between(const View& mesh, std::int32_t t, const std::vector<Crossing>& gaps, const Spot& one, const Spot& other) const {
			return std::any_of(gaps.begin(), gaps.end(), [&](const Crossing& gap) {
				return sideOf(mesh, t, gap, one) * sideOf(mesh, t, gap, other) < 0;
			});
		}

		// The parts of edge e of t its gaps cut it into, first to last along it, as places on t's edge. One gap can cross the
		// edge for either triangle beside it, and both have the same parts.
		void partsOf(const View& mesh, std::int32_t t, int e, std::vector<std::pair<double, double>>& parts) {
			parts.clear();
			cuts.clear();
			const auto start = static_cast<double>(e);
			const auto add	 = [&](double place) {
				  if (place > 0.0 && place < 1.0) {
					  cuts.push_back(place);
				  }
			};
			for (const Crossing& gap : across(mesh, t)) {
				add(gap.low - start);
				add(gap.high - start);
			}
			const std::int32_t beyond = mesh.triangle(t).neighbor[index(e)];
			const auto		   back	  = static_cast<double>(sharedEdgeIndex(mesh.triangle(beyond), t));
			for (const Crossing& gap : across(mesh, beyond)) {
				add(back + 1.0 - gap.low);
				add(back + 1.0 - gap.high);
			}
			if (cuts.empty()) {
				parts.emplace_back(start, start + 1.0);
				return;
			}
			std::sort(cuts.begin(), cuts.end());
			double from = 0.0;
			for (const double cut : cuts) {
				if (cut - from > kSamePlace) {
					parts.emplace_back(start + from, start + cut);
					from = cut;
				}
			}
			parts.emplace_back(start + from, start + 1.0);
		}

		// One end of the search. The gaps across its triangle are found, and followed as far as they go.
		//
		// A walker who doesn't fit where he stands may be between walls that close in on him, with no gap between him and
		// where he fits. Widths would shut him in there, so on that ground the gaps answer. When there is a gap whichever way
		// he goes, the nearest way out is opened for him, which `opens` allows a start and not a goal.
		void prepareEnd(const View& mesh, std::int32_t t, const Spot& spot, bool opens) {
			if (diameter == 0) {
				return;
			}
			ask(t);
			const bool fits = clearOf(mesh, t, spot);
			for (const Crossing& gap : across(mesh, t)) {
				for (const std::int32_t along : gaps[index(gap.gap)].triangles) {
					noteEnd(along);
				}
			}
			if (fits) {
				return;
			}
			const NavTriangle& tri = mesh.triangle(t);
			if (across(mesh, t).empty() && std::any_of(tri.edgePairWallWidthMm.begin(), tri.edgePairWallWidthMm.end(), [&](std::int64_t width) {
					return width >= diameter;
				})) {
				return;
			}
			if (!walkOut(mesh, t, spot, false) && opens) {
				walkOut(mesh, t, spot, true);
			}
		}

	  private:
		static constexpr std::uint8_t kCorner		= 1;
		static constexpr std::uint8_t kCrossableWall = 2;
		static constexpr double		  kSamePlace	= 1e-9;
		// A corner this near the line past it sticks out by no more than rounding.
		static constexpr double kFlatMm = 1.5;

		struct Gap {
			std::vector<std::int32_t> triangles; // it crosses, in order
			bool					  open = false;
		};

		const Surface*		surface	 = nullptr;
		const SearchBelief* belief	 = nullptr;
		Touched*			touched	 = nullptr;
		double				radius	 = 0.0;
		std::int64_t		diameter = 0;

		std::vector<Gap>										gaps;
		std::vector<std::vector<Crossing>>						crossings;
		const std::vector<Crossing>								none;
		IncrementalHashMap<std::int32_t, std::int32_t, IdHash>	crossingsAt; // by triangle: which of `crossings`
		IncrementalHashMap<std::int32_t, std::uint8_t, IdHash>	answers;	 // by triangle: 1 open, 2 blocked
		IncrementalHashMap<std::int32_t, std::uint8_t, IdHash>	needs;		 // by triangle: 1 widths do, 2 gaps needed
		IncrementalHashMap<std::int32_t, std::uint8_t, IdHash>	foundNear;	 // triangles findNear has done
		IncrementalHashMap<std::int32_t, std::uint8_t, IdHash>	atEnds;		 // triangles a gap at an end crosses
		IncrementalHashMap<std::uint32_t, std::uint8_t, IdHash> facts;		 // by vertex
		IncrementalHashMap<std::uint32_t, std::uint8_t, IdHash> cornersDone; // vertices whose gaps are found
		IncrementalHashMap<std::int32_t, std::uint32_t, IdHash> visits;		 // by triangle: the walk that last entered it
		std::uint32_t											visitStamp = 0;

		// Scratch.
		struct Fan {
			std::int32_t triangle = 0;
			int			 corner	  = 0;
		};
		std::vector<Fan>		  fan;
		std::vector<std::int32_t> nearTriangles;
		std::vector<std::int32_t> cornerTriangles;
		std::vector<double>		  cuts;
		struct Step {
			std::int32_t triangle = 0;
			double		 low	  = 0.0;
			double		 high	  = 0.0;
		};
		std::vector<Step> steps;

		static std::size_t index(std::int32_t id) { return static_cast<std::size_t>(id); }

		static bool inside(const Crossing& gap, double place) { return place > gap.low && place < gap.high; }

		static int cornerOf(const NavTriangle& t, std::uint32_t vertex) { return t.v[0] == vertex ? 0 : (t.v[1] == vertex ? 1 : 2); }

		Spot cornerSpot(const View& mesh, const NavTriangle& t, int i) const { return surface->spot(mesh.vertex(t.v[index(i % 3)])); }

		double distanceTo(const Spot& from, const Spot& a, const Spot& b) const {
			return surface->distance(from, surface->shortestCrossing(a, b, from, from));
		}

		void ask(std::int32_t t) {
			if (needs.find(t) == nullptr) {
				needs.insert(t, 2);
			} else {
				*needs.find(t) = 2;
			}
		}
		void noteEnd(std::int32_t t) {
			if (atEnds.find(t) == nullptr) {
				atEnds.insert(t, 1);
			}
		}

		bool blocked(const View& mesh, std::int32_t t) {
			if (const std::uint8_t* known = answers.find(t)) {
				++lookups;
				return *known == 2;
			}
			++reads;
			touched->add(t);
			const bool shut = !traversable(mesh, t, *belief);
			answers.insert(t, shut ? 2 : 1);
			return shut;
		}

		bool obstacleEdge(const View& mesh, std::int32_t t, int e) {
			const std::int32_t beyond = mesh.triangle(t).neighbor[index(e)];
			return beyond < 0 || blocked(mesh, beyond);
		}

		void restamp() {
			if (++visitStamp == 0) {
				visits.clear();
				visitStamp = 1;
			}
		}
		bool firstVisit(std::int32_t t) {
			if (std::uint32_t* stamp = visits.find(t)) {
				return std::exchange(*stamp, visitStamp) != visitStamp;
			}
			visits.insert(t, visitStamp);
			return true;
		}

		// The triangles round corner i of t into `fan`, counter-clockwise, all of them. Whether the mesh ends there: then the
		// first and the last are beside its edge.
		bool walkFan(const View& mesh, std::int32_t t, int i) {
			const std::uint32_t vertex = mesh.triangle(t).v[index(i)];
			// Clockwise to where the mesh ends, if it does.
			Fan at{t, i};
			for (;;) {
				const std::int32_t next = mesh.triangle(at.triangle).neighbor[index(at.corner)];
				if (next < 0 || next == t) {
					at = next < 0 ? at : Fan{t, i};
					break;
				}
				at = {next, cornerOf(mesh.triangle(next), vertex)};
			}
			const std::int32_t first = at.triangle;
			fan.clear();
			for (;;) {
				fan.push_back(at);
				const std::int32_t next = mesh.triangle(at.triangle).neighbor[index((at.corner + 2) % 3)];
				if (next < 0 || next == first) {
					return next < 0;
				}
				at = {next, cornerOf(mesh.triangle(next), vertex)};
			}
		}

		// What a vertex is to this belief, from one walk round it.
		std::uint8_t factsAt(const View& mesh, std::int32_t t, int i) {
			const std::uint32_t vertex = mesh.triangle(t).v[index(i)];
			if (const std::uint8_t* known = facts.find(vertex)) {
				return *known;
			}
			std::uint8_t is = walkFan(mesh, t, i) ? kCorner : 0;
			for (const Fan& at : fan) {
				touched->add(at.triangle);
				if (!traversable(mesh, at.triangle, *belief)) {
					is |= kCorner;
				} else if (mesh.triangle(at.triangle).faceBlocker > 0) {
					is |= kCrossableWall;
				}
			}
			facts.insert(vertex, is);
			return is;
		}

		// Whether a width too narrow for the walker was set by a face this belief can cross.
		bool setByCrossable(const View& mesh, const NavTriangle& t, int i) const {
			if (t.edgePairWallWidthMm[index(i)] >= diameter) {
				return false;
			}
			const std::int64_t setter = t.edgePairWallWidthBlocker[index(i)];
			return setter > 0 && ((t.wallWidthBlockerIsDoor & (1U << static_cast<unsigned>(i))) != 0 || !knowsBlocker(mesh, setter, *belief));
		}

		// Whether the widths of t can't be trusted: a wall face the belief crosses is at one of its corners or set one of its
		// widths, or the width that faces it from a neighbour, or a narrow width is a corner's in the open.
		bool needsGaps(const View& mesh, std::int32_t t) {
			if (const std::uint8_t* known = needs.find(t)) {
				return *known == 2;
			}
			const NavTriangle& tri = mesh.triangle(t);
			touched->add(t);
			bool needed = false;
			for (int i = 0; i < 3 && !needed; ++i) {
				const std::int64_t wall = tri.apexWallBlocker[index(i)];
				if (wall == kMixedWallsBlocker) {
					needed = (factsAt(mesh, t, i) & kCrossableWall) != 0;
				} else if (wall != kNoBlocker) {
					needed = !knowsBlocker(mesh, wall, *belief);
				}
				needed = needed || setByCrossable(mesh, tri, i) || (tri.edgePairWallWidthMm[index(i)] < diameter && !isCorner(mesh, t, i));
				const std::int32_t beyond = tri.neighbor[index(i)];
				if (!needed && beyond >= 0) {
					const NavTriangle& facing = mesh.triangle(beyond);
					touched->add(beyond);
					needed = setByCrossable(mesh, facing, (sharedEdgeIndex(facing, t) + 2) % 3);
				}
			}
			needs.insert(t, needed ? 2 : 1);
			return needed;
		}

		// Finds the gaps of every corner less than a diameter from t, so every gap across it.
		void findNear(const View& mesh, std::int32_t t) {
			if (foundNear.find(t) != nullptr) {
				return;
			}
			foundNear.insert(t, 1);
			++searches;
			const NavTriangle&		  tri = mesh.triangle(t);
			const std::array<Spot, 3> own{cornerSpot(mesh, tri, 0), cornerSpot(mesh, tri, 1), cornerSpot(mesh, tri, 2)};
			const auto				  width = static_cast<double>(diameter);
			const auto				  nearEdge = [&](const Spot& a, const Spot& b) {
				   for (std::size_t side = 0; side < 3; ++side) {
					   const Spot& from = own[side];
					   const Spot& to	= own[(side + 1) % 3];
					   if (distanceTo(from, a, b) < width || distanceTo(a, from, to) < width || distanceTo(b, from, to) < width) {
						   return true;
					   }
				   }
				   return false;
			};
			restamp();
			firstVisit(t);
			nearTriangles.assign(1, t);
			for (std::size_t head = 0; head < nearTriangles.size(); ++head) {
				const std::int32_t at	= nearTriangles[head];
				const NavTriangle& here = mesh.triangle(at);
				for (int e = 0; e < 3; ++e) {
					const std::int32_t beyond = here.neighbor[index(e)];
					if (beyond < 0 || !firstVisit(beyond) || blocked(mesh, beyond)) {
						continue;
					}
					if (at == t || nearEdge(cornerSpot(mesh, here, e), cornerSpot(mesh, here, e + 1))) {
						nearTriangles.push_back(beyond);
					}
				}
			}
			for (const std::int32_t at : nearTriangles) {
				for (int i = 0; i < 3; ++i) {
					const std::uint32_t vertex = mesh.triangle(at).v[index(i)];
					if (cornersDone.find(vertex) != nullptr) {
						continue;
					}
					const Spot spot = cornerSpot(mesh, mesh.triangle(at), i);
					if (at != t && distanceTo(spot, own[0], own[1]) >= width && distanceTo(spot, own[1], own[2]) >= width &&
						distanceTo(spot, own[2], own[0]) >= width) {
						continue;
					}
					cornersDone.insert(vertex, 1);
					findFrom(mesh, at, i);
				}
			}
		}

		// Something seen from a corner: the edge or the end of one it is nearest at.
		struct Seen {
			std::int32_t  triangle = 0;
			int			  edge	   = 0;
			std::uint32_t vertex   = 0;
			bool		  atVertex = false;
			Spot		  spot{};
		};

		// Finds the gaps from corner i of t.
		void findFrom(const View& mesh, std::int32_t t, int i) {
			const bool ends = walkFan(mesh, t, i);
			const auto open = [&](const Fan& at) { return !blocked(mesh, at.triangle); };
			bool	   wide = true;
			for (const Fan& at : fan) {
				const NavTriangle& tri = mesh.triangle(at.triangle);
				wide = wide && (!open(at) || (tri.faceBlocker == kNoBlocker && tri.edgePairWallWidthMm[index(at.corner)] >= diameter));
			}
			if (wide) {
				return;
			}
			const std::size_t count = fan.size();
			std::size_t		  first = 0; // the first after a blocked one, or after the mesh's edge
			if (!ends) {
				while (first < count && (open(fan[first]) || !open(fan[(first + 1) % count]))) {
					++first;
				}
				if (first == count) {
					return; // open all round, or shut
				}
				++first;
			}
			const Spot corner = cornerSpot(mesh, mesh.triangle(t), i);
			// Each stretch of open ground round the corner that is more than half a turn.
			std::vector<Fan> sector;
			std::vector<Fan> wideSectors;
			const auto		 finish = [&] {
				  if (!sector.empty()) {
					  const Spot start	 = cornerSpot(mesh, mesh.triangle(sector.front().triangle), sector.front().corner + 1);
					  bool		 past	 = false;
					  Spot		 last{};
					  for (const Fan& at : sector) {
						  last = cornerSpot(mesh, mesh.triangle(at.triangle), at.corner + 2);
						  past = past || surface->lean(corner, start, last) < 0.0;
					  }
					  if (past && distanceTo(corner, start, last) > kFlatMm) {
						  wideSectors.insert(wideSectors.end(), sector.begin(), sector.end());
					  }
				  }
				  sector.clear();
			};
			for (std::size_t step = 0; step < count; ++step) {
				const Fan& at = fan[(first + step) % count];
				if (open(at)) {
					sector.push_back(at);
				} else {
					finish();
				}
			}
			finish();
			if (wideSectors.empty()) {
				return;
			}

			std::vector<Seen>		   seen;
			std::vector<std::uint32_t> notNearest; // vertices with something nearer beside them
			const auto				   width = static_cast<double>(diameter);
			restamp();
			cornerTriangles.clear();
			for (const Fan& at : wideSectors) {
				firstVisit(at.triangle);
				cornerTriangles.push_back(at.triangle);
			}
			const std::uint32_t own = mesh.triangle(t).v[index(i)];
			for (std::size_t head = 0; head < cornerTriangles.size(); ++head) {
				const std::int32_t at	= cornerTriangles[head];
				const NavTriangle& here = mesh.triangle(at);
				for (int e = 0; e < 3; ++e) {
					const std::uint32_t from = here.v[index(e)];
					const std::uint32_t to	 = here.v[index((e + 1) % 3)];
					if (from == own || to == own) {
						if (obstacleEdge(mesh, at, e)) {
							notNearest.push_back(from == own ? to : from);
						}
						continue;
					}
					const Spot a	   = cornerSpot(mesh, here, e);
					const Spot b	   = cornerSpot(mesh, here, e + 1);
					const Spot nearest = surface->shortestCrossing(a, b, corner, corner);
					if (surface->distance(corner, nearest) >= width) {
						continue;
					}
					if (!obstacleEdge(mesh, at, e)) {
						const std::int32_t beyond = here.neighbor[index(e)];
						if (firstVisit(beyond)) {
							cornerTriangles.push_back(beyond);
						}
						continue;
					}
					const bool atA = surface->same(nearest, a);
					const bool atB = surface->same(nearest, b);
					if (!atA) {
						notNearest.push_back(from);
					}
					if (!atB) {
						notNearest.push_back(to);
					}
					const std::uint32_t vertex = atA ? from : to;
					if (!(atA || atB) ||
						std::none_of(seen.begin(), seen.end(), [&](const Seen& other) { return other.atVertex && other.vertex == vertex; })) {
						seen.push_back({at, e, vertex, atA || atB, nearest});
					}
				}
			}
			for (const Seen& target : seen) {
				if (target.atVertex && std::find(notNearest.begin(), notNearest.end(), target.vertex) != notNearest.end()) {
					continue;
				}
				for (const Fan& at : wideSectors) {
					const NavTriangle& tri = mesh.triangle(at.triangle);
					if (surface->lean(corner, cornerSpot(mesh, tri, at.corner + 1), target.spot) >= 0.0 &&
						surface->lean(corner, target.spot, cornerSpot(mesh, tri, at.corner + 2)) > 0.0) {
						if (reaches(mesh, at, corner, target)) {
							keepSteps();
						}
						break;
					}
				}
			}
		}

		// Follows the line from a corner to what it is to see, into `steps`. False when something is in the way.
		bool reaches(const View& mesh, const Fan& start, const Spot& corner, const Seen& target) {
			steps.clear();
			std::int32_t	   t   = start.triangle;
			const NavTriangle& tri = mesh.triangle(t);
			if (target.atVertex) {
				for (const int step : {1, 2}) {
					const int at = (start.corner + step) % 3;
					if (tri.v[index(at)] == target.vertex) {
						steps.push_back({t, static_cast<double>(std::min(start.corner, at)), static_cast<double>(std::max(start.corner, at))});
						const int		   edge	  = step == 1 ? start.corner : at;
						const std::int32_t beyond = tri.neighbor[index(edge)];
						if (beyond >= 0 && !blocked(mesh, beyond)) {
							const int one	= cornerOf(mesh.triangle(beyond), target.vertex);
							const int other = cornerOf(mesh.triangle(beyond), tri.v[index(start.corner)]);
							steps.push_back({beyond, static_cast<double>(std::min(one, other)), static_cast<double>(std::max(one, other))});
						}
						return true;
					}
				}
			}
			int	   e	 = (start.corner + 1) % 3;
			double entry = static_cast<double>(start.corner);
			for (;;) {
				const NavTriangle& here = mesh.triangle(t);
				const double	   a	= surface->lean(corner, target.spot, cornerSpot(mesh, here, e));
				const double	   b	= surface->lean(corner, target.spot, cornerSpot(mesh, here, e + 1));
				const double	   part = a == b ? 0.5 : std::clamp(a / (a - b), 0.0, 1.0);
				const double	   exit = static_cast<double>(e) + part;
				steps.push_back({t, std::min(entry, exit), std::max(entry, exit)});
				if (obstacleEdge(mesh, t, e)) {
					return !target.atVertex && target.triangle == t && target.edge == e;
				}
				const std::int32_t beyond = here.neighbor[index(e)];
				const NavTriangle& next	  = mesh.triangle(beyond);
				const int		   back	  = sharedEdgeIndex(next, t);
				const int		   far	  = (back + 2) % 3;
				entry					  = static_cast<double>(back) + 1.0 - part;
				t						  = beyond;
				if (target.atVertex && next.v[index(far)] == target.vertex) {
					steps.push_back({t, std::min(entry, static_cast<double>(far)), std::max(entry, static_cast<double>(far))});
					return true;
				}
				if (steps.size() > cornerTriangles.size()) {
					return false; // it left the ground looked over
				}
				// A corner on the line counts as left of it.
				e = surface->lean(corner, target.spot, cornerSpot(mesh, next, far)) >= 0.0 ? (back + 1) % 3 : far;
			}
		}

		void keepSteps() {
			const auto id = static_cast<std::int32_t>(gaps.size());
			Gap&	   gap = gaps.emplace_back();
			for (const Step& step : steps) {
				gap.triangles.push_back(step.triangle);
				const std::int32_t* at = crossingsAt.find(step.triangle);
				if (at == nullptr) {
					crossingsAt.insert(step.triangle, static_cast<std::int32_t>(crossings.size()));
					crossings.emplace_back();
					at = crossingsAt.find(step.triangle);
				}
				crossings[index(*at)].push_back({id, step.low, step.high});
			}
		}

		// The side of a gap a spot of triangle t is on: 1 the side `inside` means, -1 the other, 0 on it.
		int sideOf(const View& mesh, std::int32_t t, const Crossing& gap, const Spot& spot) const {
			const NavTriangle& tri = mesh.triangle(t);
			const Spot		   a = cornerSpot(mesh, tri, 0);
			const Spot		   b = cornerSpot(mesh, tri, 1);
			const Spot		   c = cornerSpot(mesh, tri, 2);
			using Shares			 = std::array<double, 3>;
			const Shares at{surface->lean(b, c, spot), surface->lean(c, a, spot), surface->lean(a, b, spot)};
			const auto	 shares = [](double place) {
				  const int	   edge = std::min(static_cast<int>(place), 2);
				  const double part = place - static_cast<double>(edge);
				  Shares	   made{};
				  made[index(edge)]			  = 1.0 - part;
				  made[index((edge + 1) % 3)] = part;
				  return made;
			};
			const Shares low	= shares(gap.low);
			const Shares high	= shares(gap.high);
			const double turned = at[0] * (low[1] * high[2] - low[2] * high[1]) + at[1] * (low[2] * high[0] - low[0] * high[2]) +
								  at[2] * (low[0] * high[1] - low[1] * high[0]);
			const double size = std::abs(at[0]) + std::abs(at[1]) + std::abs(at[2]);
			return std::abs(turned) <= 1e-12 * size ? 0 : (turned < 0.0 ? 1 : -1);
		}

		// Whether the walker fits where he stands: nothing in the way within his radius.
		bool clearOf(const View& mesh, std::int32_t t, const Spot& spot) {
			restamp();
			firstVisit(t);
			nearTriangles.assign(1, t);
			for (std::size_t head = 0; head < nearTriangles.size(); ++head) {
				const std::int32_t at	= nearTriangles[head];
				const NavTriangle& here = mesh.triangle(at);
				for (int e = 0; e < 3; ++e) {
					if (distanceTo(spot, cornerSpot(mesh, here, e), cornerSpot(mesh, here, e + 1)) >= radius) {
						continue;
					}
					if (obstacleEdge(mesh, at, e)) {
						return false;
					}
					if (const std::int32_t beyond = here.neighbor[index(e)]; firstVisit(beyond)) {
						nearTriangles.push_back(beyond);
					}
				}
			}
			return true;
		}

		// Ground reached from an end that the walker doesn't fit at.
		struct Out {
			double		 walked = 0.0;
			std::int32_t from	= -1; // the one it was reached from
			std::int32_t triangle = 0;
			double		 place = -1.0; // the middle of the part of the edge come in by; under 0 for the end itself
			Spot		 spot{};
			std::vector<std::int32_t> crossed;
		};

		// Goes out from an end over ground where he doesn't fit, nearest first, until he does, asking for the gaps of every
		// triangle on the way. With `crossing` he goes across gaps too, and those on the way he takes are open from then on.
		// Whether he comes to where he fits.
		bool walkOut(const View& mesh, std::int32_t t, const Spot& spot, bool crossing) {
			std::vector<Out>													 outs{{0.0, -1, t, -1.0, spot, {}}};
			using Next = std::pair<double, std::int32_t>;
			std::priority_queue<Next, std::vector<Next>, std::greater<Next>>	 open;
			std::vector<std::pair<std::int32_t, double>>						 done;
			std::vector<std::pair<double, double>>								 parts;
			open.push({0.0, 0});
			while (!open.empty()) {
				const std::int32_t id = open.top().second;
				open.pop();
				const Out at = outs[index(id)];
				if (std::find(done.begin(), done.end(), std::pair(at.triangle, at.place)) != done.end()) {
					continue;
				}
				done.emplace_back(at.triangle, at.place);
				const NavTriangle tri	 = mesh.triangle(at.triangle);
				const int		  entry = at.place < 0.0 ? -1 : static_cast<int>(at.place);
				for (int e = 0; e < 3; ++e) {
					const std::int32_t beyond = tri.neighbor[index(e)];
					if (e == entry || beyond < 0 || blocked(mesh, beyond)) {
						continue;
					}
					if (entry >= 0 && tri.edgePairWallWidthMm[index(apexVertexOfEdgePair(entry, e))] >= diameter) {
						if (crossing) {
							for (std::int32_t back = id; back >= 0; back = outs[index(back)].from) {
								for (const std::int32_t gap : outs[index(back)].crossed) {
									gaps[index(gap)].open = true;
								}
							}
							dropOpen();
						}
						return true;
					}
					ask(beyond);
					partsOf(mesh, at.triangle, e, parts);
					const std::vector<Crossing> here = across(mesh, at.triangle);
					const double				back = static_cast<double>(sharedEdgeIndex(mesh.triangle(beyond), at.triangle));
					for (const auto& [low, high] : parts) {
						const double middle = (low + high) / 2.0;
						Out			 next{0.0, id, beyond, back + 1.0 - (middle - static_cast<double>(e)), {}, {}};
						for (const Crossing& gap : here) {
							const int side = entry < 0 ? sideOf(mesh, at.triangle, gap, at.spot) : (inside(gap, at.place) ? 1 : -1);
							if (side != 0 && (side > 0) != inside(gap, middle)) {
								next.crossed.push_back(gap.gap);
							}
						}
						if (!next.crossed.empty() && !crossing) {
							continue;
						}
						const Spot from = cornerSpot(mesh, tri, e);
						const Spot way	= cornerSpot(mesh, tri, e + 1) - from;
						next.spot		= surface->shortestCrossing(from + way * (low - static_cast<double>(e)), from + way * (high - static_cast<double>(e)), at.spot, at.spot);
						next.walked		= at.walked + surface->distance(at.spot, next.spot);
						open.push({next.walked, static_cast<std::int32_t>(outs.size())});
						outs.push_back(std::move(next));
					}
				}
			}
			return false;
		}

		void dropOpen() {
			for (std::vector<Crossing>& at : crossings) {
				std::erase_if(at, [this](const Crossing& gap) { return gaps[index(gap.gap)].open; });
			}
		}
	};

} // namespace geometry::nav::search
