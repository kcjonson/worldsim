#pragma once

#include <cstdint>

// What nav::globe::RouteQueue shares out and answers with.

namespace nav {

	// Work a slice may do, in expansions' worth (SearchState::work; the wall gate's reads and
	// lookups cost fractions of one, PathQuery.h's kWorkPerClearanceRead and
	// kWorkPerClearanceLookup over kWorkPerExpansion): about 8 ms of route worker a tick, half a
	// 60 Hz frame, leaving the rest for the patch job and slow searches. A count, so answers
	// land on the same slice on any machine.
	constexpr std::uint32_t kRouteWorkPerSlice = 18000;
	// The most a request spends in one turn, so short requests are not held behind a long one.
	constexpr std::uint32_t kRouteQuantum = 2000;

	using RouteTicket					 = std::uint64_t;
	constexpr RouteTicket kNoRouteTicket = 0;

	enum class RouteOutcome {
		Routed,		  // a goal is reached
		NoKnownWay,	  // explored everything this mover can reach on meshed ground, or no goal can be stood on
		AwaitingMesh, // the start, or a goal, is off the mesh where ground is on its way in: ask again once it lands
	};

	// The mesh as a slice read it.
	struct RouteMeshEpochs {
		std::uint64_t labels  = 0; // PatchableMesh::components().epoch()
		std::uint64_t patches = 0; // PatchableMesh::epoch()
	};

	// One turn of a slice: a request given up to `granted` work, and what it spent. A
	// search may close one label past what it is granted, only to accept the goal that ends
	// it, so a turn spends at most granted + 1 (SearchState::work carries what a last
	// expansion read past that into the request's next turns).
	struct RouteTurn {
		RouteTicket	  ticket  = kNoRouteTicket;
		std::uint32_t granted = 0;
		std::uint32_t spent	  = 0;
		bool		  ended	  = false;
	};

} // namespace nav
