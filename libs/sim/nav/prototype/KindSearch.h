#pragma once

#include "KindMesh.h"

#include <globe/PathQuery.h>
#include <nav/PathQuery.h>

#include <cstdint>
#include <memory>
#include <span>

// The game's path search over a KindMesh, by its own code (nav/PathSearch.h): only what a mover may cross is different. The
// truth keeps to detailed ground, and a belief crosses sparse ground too.

namespace geometry::nav {

	extern template class PathSearch<globe::KindView>;

} // namespace geometry::nav

namespace geometry::globe {

	using KindSearch = nav::PathSearch<KindView>;

	// `goalSidePhase` is SearchArgs', and nothing without one: from the start only.
	PathResult pathThrough(
		const KindView&			 mesh,
		const Place&			 start,
		const Place&			 goal,
		std::int64_t			 agentRadiusMillimeters,
		const nav::BeliefFilter& belief = {},
		std::uint32_t			 goalSidePhase = 0
	);

	std::int32_t standingTriangle(const KindView& mesh, const Place& place, const nav::BeliefFilter& belief = {});

	// What a search from the start that finds no way spends: the game's own, run until there is nowhere left to go. The goal is
	// only what it heads for, and it goes on past it.
	class KindFlood {
	  public:
		explicit KindFlood(SearchArgs args);
		KindFlood(KindFlood&&) noexcept;
		KindFlood& operator=(KindFlood&&) noexcept;
		~KindFlood();

		// Does about so much work. Whether it has run dry.
		bool step(const KindView& mesh, std::int64_t most);

		std::int64_t				  expansions() const;
		std::int64_t				  work() const; // as KindSearch counts it
		std::span<const std::int32_t> touchedTriangles() const;

	  private:
		struct Impl;
		std::unique_ptr<Impl> impl;
	};

} // namespace geometry::globe
