#include "PathQuery.h"

#include "ApexView.h"
#include "Frame.h"
#include "PathSurface.h"
#include "PlainVector.h"
#include "SnappedOutline.h"
#include "Spots.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace geometry::nav {

	template class PathSearch<globe::NavView>;

} // namespace geometry::nav

namespace geometry::globe {

	PathResult pathThrough(
		const NavView&			 mesh,
		const Place&			 start,
		const Place&			 goal,
		std::int64_t			 agentRadiusMillimeters,
		const nav::BeliefFilter& belief
	) {
		return nav::search::pathOver(mesh.resolved(), start, goal, agentRadiusMillimeters, belief);
	}

	std::int32_t standingTriangle(const NavView& mesh, const Place& place, const nav::BeliefFilter& belief) {
		return nav::search::standingOn(mesh.resolved(), place, belief);
	}

	// Floods the search's own states: a triangle and the edge it was entered by, which is not left by again. A walk turned round
	// passes the same gates, so the states he can come to from a goal, each turned round, are those that lead to it: he has a
	// way there once a state of the one flood is one of the other's turned round.
	struct ReachFrom::Impl {
		struct Flood {
			using Open = std::pair<double, std::int64_t>; // how far from `toward`, squared, and the state
			std::unordered_set<std::int64_t>							 states;
			std::priority_queue<Open, std::vector<Open>, std::greater<>> open;

			// Each state is gone on from once.
			std::size_t steps() const { return states.size() - open.size(); }
		};
		// What was read besides the states' own triangles and those across their edges.
		struct Read {
			nav::search::BeliefClearance clearance;
			nav::search::Touched		 touched;
		};

		NavView						mesh;
		PlainVector3				toward;
		std::int64_t				radius = 0;
		nav::SearchBelief			belief;
		bool							 isOverPatches = false;
		std::int32_t				startTriangle = -1;
		Flood						his;
		Read							 hisRead;
		Flood							 goals;		// from the goal last asked about
		Read							 goalsRead; // over patches alone, where the two sides go stale apart
		std::optional<std::int32_t>		 halfAsked; // the triangle of a goal not answered yet
		std::unordered_set<std::int64_t> shut; // states of goals' floods that ran dry: he comes to none of them turned round
		std::unordered_set<std::int64_t> met;  // and of those that met his, over patches alone: what the answers were read from
		std::size_t						 metSteps = 0; // those floods took, all together

		Read& readOf(const Flood& flood) { return isOverPatches && &flood != &his ? goalsRead : hisRead; }

		std::int32_t standing(const Place& place, Read& read) const {
			const nav::search::PathSurface<NavView> surface(mesh, place);
			const auto								touch = [&](std::int32_t each) {
				 if (isOverPatches) {
					 read.touched.add(each);
				 }
			};
			const std::int32_t triangle = nav::search::standOn(mesh, surface.locate(mesh, place), place, belief, touch);
			return triangle >= 0 && nav::search::traversable(mesh, triangle, belief) ? triangle : -1;
		}

		static std::int64_t stateOf(std::int32_t triangle, int entry) { return 3 * static_cast<std::int64_t>(triangle) + entry; }

		bool isCrossed(std::int32_t triangle, int edge) const {
			const nav::NavTriangle& from = mesh.triangle(triangle);
			const std::int32_t		across = from.neighbor[edge];
			const bool isTooNarrow = from.edgeOpening[edge] != nav::kNoOpening && from.edgeClearWidthMm[edge] < nav::search::discDiameterMm(radius);
			return across >= 0 && !isTooNarrow && nav::search::traversable(mesh, across, belief);
		}

		bool fitsThrough(std::int32_t triangle, int entry, int leaving, Read& read) const {
			const int		   apex = nav::search::apexVertexOfEdgePair(entry, leaving);
			const std::int64_t diameter = nav::search::discDiameterMm(radius);
			return nav::search::widthAdmits(mesh.triangle(triangle), apex, diameter) &&
				   read.clearance.admits(mesh, triangle, apex, diameter, radius, belief, read.touched);
		}

		double fromToward(std::int32_t triangle, int edge) const {
			const nav::NavTriangle& corners = mesh.triangle(triangle);
			const Planet&			planet = mesh.mesh->globe();
			const PlainVector3 middle = (spotOf(planet, mesh.vertex(corners.v[edge])) + spotOf(planet, mesh.vertex(corners.v[(edge + 1) % 3]))) * 0.5;
			return dot(middle - toward, middle - toward);
		}

		// Leaves a triangle by one of its edges. Whether that is a state of `other` turned round.
		bool leave(Flood& flood, const Flood& other, std::int32_t triangle, int edge) const {
			const std::int32_t across = mesh.triangle(triangle).neighbor[edge];
			const int		   entry = nav::search::sharedEdgeIndex(mesh.triangle(across), triangle);
			if (entry < 0) {
				return false;
			}
			// What a shut state leads to is shut too, for a goal's flood. He may come to one himself, from the other end.
			const std::int64_t state = stateOf(across, entry);
			if ((&flood == &his || !shut.contains(state)) && flood.states.insert(state).second) {
				flood.open.push({fromToward(triangle, edge), state});
			}
			return other.states.contains(stateOf(triangle, edge));
		}

		// Starts a flood in a triangle, which asks no width of him. Whether that meets `other`.
		bool start(Flood& flood, const Flood& other, std::int32_t triangle) const {
			bool isMet = false;
			for (int edge = 0; edge < 3; ++edge) {
				isMet = (isCrossed(triangle, edge) && leave(flood, other, triangle, edge)) || isMet;
			}
			return isMet;
		}

		// Goes on from the flood's next state. Whether that meets `other`.
		bool step(Flood& flood, const Flood& other) {
			const std::int64_t state = flood.open.top().second;
			flood.open.pop();
			const auto triangle = static_cast<std::int32_t>(state / 3);
			const auto entry = static_cast<int>(state % 3);
			bool	   isMet = false;
			Read&	   read = readOf(flood);
			for (int edge = 0; edge < 3; ++edge) {
				if (edge != entry && isCrossed(triangle, edge) && fitsThrough(triangle, entry, edge, read)) {
					isMet = leave(flood, other, triangle, edge) || isMet;
				}
			}
			return isMet;
		}

		bool end(bool isReached) {
			halfAsked.reset();
			if (!isReached && goals.open.empty()) {
				shut.merge(goals.states);
			} else if (isOverPatches) {
				metSteps += goals.steps();
				met.merge(goals.states);
			}
			return isReached;
		}

		std::optional<bool> reachesTriangle(std::int32_t goal, std::size_t& steps) {
			if (startTriangle < 0 || goal < 0 || !nav::search::traversable(mesh, goal, belief)) {
				return false;
			}
			if (goal == startTriangle) {
				return true;
			}
			if (halfAsked != goal) {
				goals = {};
				halfAsked = goal;
				if (start(goals, his, goal)) {
					return end(true);
				}
			}
			while (!his.open.empty() && !goals.open.empty()) {
				if (steps == 0) {
					return std::nullopt;
				}
				--steps;
				if (step(goals, his)) {
					return end(true);
				}
				// Kept for many goals, his side goes on only once theirs have come as far: a shut one then finds it there already.
				// Those that met it count all together, so that it grows with each and soon holds the ground they are on.
				if (!isOverPatches || his.steps() < metSteps + goals.steps()) {
					steps -= std::min<std::size_t>(steps, 1);
					if (step(his, goals)) {
						return end(true);
					}
				}
			}
			return end(false);
		}

		bool reachesTriangle(std::int32_t goal) {
			std::size_t steps = std::numeric_limits<std::size_t>::max();
			return reachesTriangle(goal, steps) == true;
		}

		static bool holds(const std::unordered_set<std::int64_t>& states, std::int32_t triangle) {
			return states.contains(stateOf(triangle, 0)) || states.contains(stateOf(triangle, 1)) || states.contains(stateOf(triangle, 2));
		}

		// Whether `isRead` takes a triangle that changed or one beside it. A triangle is read for what lies across its edges
		// too, and if it stayed as it was, what changed there is beside it still.
		template <typename IsRead>
		bool isAnyRead(std::span<const nav::ChangedTriangle> changes, const IsRead& isRead) const {
			return std::ranges::any_of(changes, [&](const nav::ChangedTriangle& change) {
				return isRead(change.id) || (mesh.mesh->triangleLive(change.id) &&
											 std::ranges::any_of(mesh.triangle(change.id).neighbor, [&](std::int32_t across) {
												 return across >= 0 && isRead(across);
											 }));
			});
		}

		Kept patched(std::span<const nav::ChangedTriangle> changes) {
			assert(isOverPatches);
			mesh = mesh.resolved();
			const auto isHis = [this](std::int32_t triangle) {
				return triangle == startTriangle || hisRead.touched.has(triangle) || holds(his.states, triangle);
			};
			if (isAnyRead(changes, isHis)) {
				return Kept::Nothing;
			}
			const auto isGoals = [this](std::int32_t triangle) {
				return goalsRead.touched.has(triangle) || holds(goals.states, triangle) || holds(shut, triangle) || holds(met, triangle);
			};
			if (isAnyRead(changes, isGoals)) {
				goals = {};
				goalsRead = {};
				halfAsked.reset();
				shut.clear();
				met.clear();
				metSteps = 0;
				return Kept::FromStart;
			}
			return Kept::All;
		}
	};

	ReachFrom::ReachFrom(
		const NavView&			 mesh,
		const Place&			 start,
		const Place&			 toward,
		std::int64_t			 agentRadiusMillimeters,
		const nav::BeliefFilter& belief,
		Lives					 lives
	)
		: impl(std::make_unique<Impl>()),
		  from(start) {
		assert(mesh.widthsCurrent());
		impl->mesh = mesh.resolved();
		impl->toward = spotOf(impl->mesh.mesh->globe(), toward);
		impl->radius = agentRadiusMillimeters;
		impl->belief = nav::copyBelief(belief);
		impl->isOverPatches = lives == Lives::OverPatches;
		impl->startTriangle = impl->standing(start, impl->hisRead);
		if (impl->startTriangle >= 0) {
			impl->start(impl->his, {}, impl->startTriangle);
		}
	}

	ReachFrom::~ReachFrom() = default;

	bool ReachFrom::reaches(const Place& goal) {
		return impl->reachesTriangle(impl->standing(goal, impl->readOf(impl->goals)));
	}

	std::optional<bool> ReachFrom::reaches(const Place& goal, std::size_t& steps) {
		return impl->reachesTriangle(impl->standing(goal, impl->readOf(impl->goals)), steps);
	}

	bool ReachFrom::canStandAtStart() const {
		return impl->startTriangle >= 0;
	}

	ReachFrom::Kept ReachFrom::patched(std::span<const nav::ChangedTriangle> changes) {
		return impl->patched(changes);
	}

	std::size_t ReachFrom::stepsFromStart() const {
		return impl->his.steps();
	}

	bool ReachFrom::reachesTriangle(std::int32_t triangle) {
		return impl->reachesTriangle(triangle);
	}

	std::optional<GroundExtent> ReachFrom::extent(std::size_t mostSteps) {
		if (impl->startTriangle < 0) {
			return std::nullopt;
		}
		impl->halfAsked.reset(); // his side goes on here without looking for that goal
		while (!impl->his.open.empty() && impl->his.steps() < mostSteps) {
			impl->step(impl->his, {});
		}
		if (!impl->his.open.empty() || impl->his.steps() > mostSteps) {
			return std::nullopt;
		}
		const Frame	 frame(impl->mesh.mesh->globe(), from);
		GroundExtent extent;
		bool		 isAtEdge = false;
		const auto	 addTriangle = [&](std::int32_t at) {
			const nav::NavTriangle& triangle = impl->mesh.triangle(at);
			isAtEdge = isAtEdge || std::ranges::any_of(triangle.neighbor, [](std::int32_t across) { return across < 0; });
			for (const auto corner : triangle.v) {
				extent.add(frame.toMeters(impl->mesh.vertex(corner)));
			}
		};
		addTriangle(impl->startTriangle);
		for (const std::int64_t state : impl->his.states) {
			addTriangle(static_cast<std::int32_t>(state / 3));
		}
		return isAtEdge ? std::nullopt : std::optional(extent);
	}

	bool passesWithin(const Planet& planet, std::span<const Place> path, const std::vector<Place>& outline, double meters) {
		if (path.empty() || outline.empty()) {
			return false;
		}
		const double reach = meters * static_cast<double>(kMillimetersPerMeter);
		// Most outlines are nowhere near, which a ball round one tells at once.
		const PlainVector3 middle = spotOf(planet, outline.front());
		double			   furthest = 0.0;
		for (const Place& corner : outline) {
			furthest = std::max(furthest, lengthOf(spotOf(planet, corner) - middle));
		}
		for (std::size_t at = 0; at < path.size(); ++at) {
			const SpotLine leg{spotOf(planet, path[at]), spotOf(planet, path[std::min(at + 1, path.size() - 1)])};
			const bool	   isPoint = leg.from == leg.to;
			if ((isPoint ? lengthOf(leg.from - middle) : leg.distanceTo(middle)) > furthest + reach) {
				continue;
			}
			for (std::size_t edge = 0; edge < outline.size(); ++edge) {
				const SpotLine side{spotOf(planet, outline[edge]), spotOf(planet, outline[(edge + 1) % outline.size()])};
				if (side.from == side.to) {
					continue;
				}
				if (isPoint ? side.distanceTo(leg.from) <= reach : side.isWithin(leg, reach)) {
					return true;
				}
			}
		}
		if (!SnappedOutline::canHold(outline)) {
			return false;
		}
		// It comes near no edge, so all of it is inside or none is.
		const SnappedOutline snapped(planet, outline);
		return snapped.middleOf(outline, path.front(), path.front(), path.front()).inside;
	}

} // namespace geometry::globe
