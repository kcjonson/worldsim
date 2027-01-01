#pragma once

#include "../nav/PathQuery.h"
#include "GroundExtent.h"
#include "PatchableMesh.h"
#include "Place.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// nav/PathQuery.h's searches on the round planet: the same search, belief, limits, and answers, with places for points.
//
// Lengths, costs, and radii are millimetres along the ground: a path runs from bend to bend by the shortest line, and its
// cost is the true length of those. Which way a path turns at a corner is worked out in doubles, good to a hundred-thousandth
// of a millimetre wherever it is, so nothing is special about a pole or a cube's edge. A leg must be shorter than half the way
// round the planet, past which there is no telling left from right.
//
// Which triangle a place is in is exact. But a place on the edge of an obstacle, or of the mesh, is rounded, and so is the
// edge, and it may come out a millimetre or two on the wrong side. An end that near to open ground stands on it.

namespace geometry::nav {

	extern template class PathSearch<globe::NavView>;

} // namespace geometry::nav

namespace geometry::globe {

	using PathResult = nav::PathResultOn<Place>;
	using SearchArgs = nav::SearchArgsOn<Place>;
	using SearchState = nav::PathSearch<NavView>;

	PathResult pathThrough(
		const NavView&			 mesh,
		const Place&			 start,
		const Place&			 goal,
		std::int64_t			 agentRadiusMillimeters,
		const nav::BeliefFilter& belief = {}
	);

	std::int32_t standingTriangle(const NavView& mesh, const Place& place, const nav::BeliefFilter& belief = {});

	// Which places a disc can walk to from one, by the search's own gates (belief, closed doors, widths), worked out only as
	// far as it is asked. It walks from both ends at once, so a small room shut off from the rest costs what the room holds.
	// The mesh's widths must be current.
	class ReachFrom {
	  public:
		enum class Lives : std::uint8_t {
			OnOneMesh,	 // the mesh may not change while it does
			OverPatches, // it is told of each (patched), so a walk may be taken a few steps at a time
		};

		// Nothing is reached from a start this belief can't stand on. The walk heads for `toward` first.
		ReachFrom(
			const NavView&			 mesh,
			const Place&			 start,
			const Place&			 toward,
			std::int64_t			 agentRadiusMillimeters,
			const nav::BeliefFilter& belief = {},
			Lives					 lives = Lives::OnOneMesh
		);
		~ReachFrom();
		ReachFrom(const ReachFrom&) = delete;
		ReachFrom& operator=(const ReachFrom&) = delete;

		// Whether pathThrough finds a path to it.
		bool reaches(const Place& goal);
		// The same for a goal standing in a triangle.
		bool reachesTriangle(std::int32_t triangle);
		// The same within `steps` steps of the walk, which those taken come off. None when that is too few to tell: asked again
		// for the same goal, it goes on from there.
		std::optional<bool> reaches(const Place& goal, std::size_t& steps);

		// How far all the ground he can come to reaches from the start: every triangle he can enter, whole. None when it isn't
		// known within `mostSteps` steps of the walk from there, those that `reaches` took among them (a triangle is up to three,
		// one for each edge it is entered by), when it runs to the edge of the mesh, past which more ground may come, or when he
		// can't stand at the start.
		std::optional<GroundExtent> extent(std::size_t mostSteps);

		bool canStandAtStart() const;

		enum class Kept : std::uint8_t {
			All,
			FromStart, // no answer given so far: each goal is to be asked again, of the walk from the start as it stands
			Nothing,   // it is no use any more, as the walk from the start read what has changed
		};
		// The mesh was patched, and these changed. Called for each report of it, widths' too, before anything else is asked.
		Kept patched(std::span<const nav::ChangedTriangle> changes);

		// Taken from the start so far, for a checksum.
		std::size_t stepsFromStart() const;

	  private:
		struct Impl;
		std::unique_ptr<Impl> impl;
		Place				  from;
	};

	// Whether a path comes this near an outline anywhere, or runs inside it: whether ground closed there is in its way.
	bool passesWithin(const Planet& planet, std::span<const Place> path, const std::vector<Place>& outline, double meters);

} // namespace geometry::globe
