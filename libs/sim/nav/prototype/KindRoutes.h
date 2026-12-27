#pragma once

#include "KindSearch.h"

#include <globe/Place.h>
#include <globe/SpaceGrid.h>
#include <nav/PathQuery.h>
#include <nav/RouteQueue.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <vector>

// The game's nav::globe::RouteQueue over a KindMesh, with these differences:
//   - The work of a slice is given to it, instead of being kRouteWorkPerSlice, so a slice may be for several ticks.
//   - The truth's requests go by the labels of detailed ground, and the others by those of all ground.
//   - It counts in the runner's steps, not its own calls, and how many of them a search may hold ground back is given to it.
//   - `runSlice` says what work it did, and `workSoFar` while it runs.

namespace prototype {

	struct RouteAsk {
		bool isHopeless = false; // RouteRequest's
		geometry::globe::Place					start;
		std::span<const geometry::globe::Place> goals; // the answer is to the one nearest by walk
		std::int64_t							radiusMillimeters = 0;
		geometry::nav::BeliefFilter				belief; // copied, so its sets may change at once
	};

	struct RouteAnswer {
		nav::RouteOutcome						outcome = nav::RouteOutcome::NoKnownWay;
		std::int32_t						goalIndex = -1; // in RouteAsk::goals; -1 unless Routed
		std::vector<geometry::globe::Place> waypoints;		// from the start to the goal; none unless Routed
		double								lengthMeters = 0.0;
		nav::RouteMeshEpochs						epochs; // of the mesh it was last read from
		std::uint64_t						begunOn = 0; // the mesh's epoch as its search began, or began again
		std::uint32_t						restarts = 0;
		std::int64_t						expansions = 0;
	};

	class KindRoutes {
	  public:
		// An answer nobody takes for this long is dropped: whoever asked is gone.
		static constexpr std::uint64_t kUntakenTicks = 600;

		// Whether ground at a place is on its way into the mesh (NavFeed::isComing).
		explicit KindRoutes(std::uint64_t mostHeldSteps)
			: mostHeldSteps(mostHeldSteps) {}

		using IsComing = std::function<bool(const geometry::globe::Place&)>;

		nav::RouteTicket request(const geometry::globe::KindMesh& mesh, const RouteAsk& ask, const IsComing& isComing);
		// Once there is an answer, and once only.
		std::optional<RouteAnswer> take(nav::RouteTicket ticket);
		// Whether it is being searched for or its answer waits to be taken. One that isn't never will be answered.
		bool isLive(nav::RouteTicket ticket) const { return tickets.contains(ticket); }

		void note(const geometry::globe::PatchReport& report);
		// Hands out what the last slice found and lets in what was asked since. Whether there is anything to search for.
		bool admit(std::uint32_t step);
		// Returns the work it did.
		std::int64_t runSlice(const geometry::globe::KindView& mesh, std::int64_t most);
		std::int64_t workSoFar() const { return work.load(std::memory_order_acquire); }

		// Whether ground that can wait should, as of the last `admit` (NavFeedBudget::holdGrounds).
		bool holdsGrounds() const { return heldInARow > 0; }

	  private:
		struct Ticket {
			std::vector<std::int32_t>  goalIndices; // in the request's goals, of those searched for
			bool					   goalComing = false;
			std::uint64_t			   holdFrom = 0; // the first tick it was still running after a turn
			std::optional<RouteAnswer> answer;
			std::uint64_t			   answeredAt = 0;
		};

		struct Route {
			nav::RouteTicket					 ticket = nav::kNoRouteTicket;
			geometry::globe::KindSearch search;
			std::uint32_t				 restarts = 0;
			bool						 hadTurn = false;
			std::uint64_t				 begunOn = 0; // 0 until it has
			// Round the triangles it has read, and how many of them so far.
			std::optional<geometry::globe::SpaceBox> readIn;
			std::size_t								 boxed = 0;
			nav::RouteMeshEpochs							 epochs; // once ended
		};

		// Puts it back among the running.
		void		restart(Route&& route);
		static bool hasRead(const Route& route, const geometry::globe::PatchReport& report);
		static void growBox(Route& route, const geometry::globe::KindMesh& mesh);
		RouteAnswer answerOf(const Route& route, const Ticket& ticket) const;
		void		noteSlice();
		void		countHeld();
		void		dropUntaken();
		std::size_t firstFrom(nav::RouteTicket ticket) const;
		bool		takeTurn(std::size_t at, std::int64_t& left, const geometry::globe::KindView& mesh);

		std::uint64_t			  mostHeldSteps;
		std::atomic<std::int64_t> work = 0;

		// The main thread's.
		nav::RouteTicket					  nextTicket = 1;
		std::map<nav::RouteTicket, Ticket> tickets;
		std::vector<Route>			  inbox;
		std::uint64_t				  tick = 0;
		std::uint32_t				  heldInARow = 0;

		// The slice's.
		std::vector<Route>	   running; // by ticket
		std::vector<Route>	   ended;
		std::vector<nav::RouteTurn> turns;
		bool				   hasRun = false;
		nav::RouteTicket			   nextTurn = nav::kNoRouteTicket;
	};

} // namespace prototype
