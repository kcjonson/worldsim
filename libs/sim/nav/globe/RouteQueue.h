#pragma once

#include "../ClosedDoors.h"
#include "../RouteQueue.h"

#include <globe/PatchableMesh.h>
#include <globe/PathQuery.h>
#include <globe/Place.h>
#include <globe/SpaceGrid.h>
#include <nav/PathQuery.h>
#include <ticks/Tick.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <vector>

// Routes over the round planet's nav mesh, by ticket (nav/RouteQueue.h has the limits):
//   - A request that no search is needed for is answered at once: the mesh's component labels say when no goal can be
//     reached from the start whatever a mover's size and belief.
//   - The others share kRouteWorkPerSlice work a tick, and a search goes on over the ticks until it ends. Work is counted
//     and never timed, so an answer comes on the same tick on any machine.
//   - A search that read a triangle a patch changed starts again, also when it has ended and its answer isn't out yet. So
//     no answer is of a mesh that has changed where it was read.
//   - A long search asks that ground which can wait does wait, for at most kMostHeldTicks over its life.
//
// Each tick, on the main thread: `note` every report of the mesh since the last slice, `admit`, and if that says so start
// `runSlice`, on whatever thread. While it runs the mesh may only be read, and of this only `request`, `refuse`, `cancel`,
// `dropFor`, `dropAskedBy`, `take`, and `isLive` may be called.
//
// A slice's work is shared by turns of at most kRouteQuantum. Each request new since the last slice gets one, in ticket
// order. Then all that are running take turns in ticket order, from the one after the last to have had such a turn.

namespace nav::globe {

	struct RouteAsk {
		geometry::globe::Place					start;
		std::span<const geometry::globe::Place> goals; // the answer is to the one nearest by walk
		std::int64_t							radiusMillimeters = 0;
		geometry::nav::BeliefFilter				belief; // copied, so its sets may change at once
		RouteMover								mover = RouteMover::Person;
		std::uint64_t							askedBy = 0; // for dropAskedBy; 0 is nobody
	};

	struct RouteAnswer {
		RouteOutcome						outcome = RouteOutcome::NoKnownWay;
		std::int32_t						goalIndex = -1; // in RouteAsk::goals; -1 unless Routed
		std::vector<geometry::globe::Place> waypoints;		// from the start to the goal; none unless Routed
		double								lengthMeters = 0.0;
		RouteMeshEpochs						epochs; // of the mesh it was last read from
		std::uint32_t						restarts = 0;
		std::int64_t						expansions = 0;
	};

	struct RouteStats {
		std::uint64_t requests = 0;
		std::uint64_t answeredAtOnce = 0;
		std::uint64_t answered = 0; // taken
		std::uint64_t outstanding = 0;
		std::uint64_t dropped = 0;	// for want of a taker
		std::uint64_t restarts = 0; // of those taken
		std::uint64_t slices = 0;
		std::uint64_t sliceWork = 0;
		std::uint32_t lastSliceWork = 0;
		std::uint32_t maxSliceWork = 0;
		std::uint64_t ticksHeld = 0;
		std::uint32_t longestHold = 0;
	};

	class RouteQueue {
	  public:
		static constexpr std::uint64_t kMostHeldTicks = ticks::updatesFor(4.0);
		// An answer nobody takes for this long is dropped: whoever asked is gone.
		static constexpr std::uint64_t kUntakenTicks = ticks::updatesFor(10.0);

		// Whether ground at a place is on its way into the mesh (NavFeed::isComing).
		using IsComing = std::function<bool(const geometry::globe::Place&)>;

		RouteTicket request(const geometry::globe::PatchableMesh& mesh, const RouteAsk& ask, const IsComing& isComing);
		// A ticket answered already: no known way.
		RouteTicket refuse();
		void		cancel(RouteTicket ticket);
		// Cancels all of their kind, answered or not. Other doors are closed to them: a search keeps the ones it was asked with, and
		// its goals were picked by them, so whoever finds his ticket gone asks again from where he is by then.
		void dropFor(RouteMover mover);
		void dropAskedBy(std::uint64_t asker);
		// Once there is an answer, and once only.
		std::optional<RouteAnswer> take(RouteTicket ticket);
		// Whether it is being searched for or its answer waits to be taken. One that isn't never will be answered.
		bool isLive(RouteTicket ticket) const { return tickets.contains(ticket); }

		void note(const geometry::globe::PatchReport& report);
		// Hands out what the last slice found and lets in what was asked since. Whether there is anything to search for.
		bool admit();
		void runSlice(const geometry::globe::NavView& mesh);

		// Whether ground that can wait should, as of the last `admit` (NavFeedBudget::holdGrounds).
		bool holdsGrounds() const { return heldInARow > 0; }

		std::span<const RouteTurn> lastSlice() const { return turns; }
		const RouteStats&		   stats() const { return counts; }

	  private:
		struct Ticket {
			std::vector<std::int32_t>  goalIndices; // in the request's goals, of those searched for
			bool					   goalComing = false;
			std::uint64_t			   holdFrom = 0; // the first tick it was still running after a turn
			std::optional<RouteAnswer> answer;
			std::uint64_t			   answeredAt = 0;
			RouteMover				   mover = RouteMover::Person;
			std::uint64_t			   askedBy = 0;
		};

		struct Route {
			RouteTicket					 ticket = kNoRouteTicket;
			geometry::globe::SearchState search;
			std::uint32_t				 restarts = 0;
			bool						 hadTurn = false;
			// Round the triangles it has read, and how many of them so far.
			std::optional<geometry::globe::SpaceBox> readIn;
			std::size_t								 boxed = 0;
			RouteMeshEpochs							 epochs; // once ended
		};

		// Puts it back among the running.
		void		restart(Route&& route);
		static bool hasRead(const Route& route, const geometry::globe::PatchReport& report);
		static void growBox(Route& route, const geometry::globe::PatchableMesh& mesh);
		RouteAnswer answerOf(const Route& route, const Ticket& ticket) const;
		void		dropWhere(const std::function<bool(const Ticket&)>& isDropped);
		void		noteSlice();
		void		countHeld();
		void		dropUntaken();
		std::size_t firstFrom(RouteTicket ticket) const;
		bool		takeTurn(std::size_t at, std::uint32_t& left, const geometry::globe::NavView& mesh);

		// The main thread's.
		RouteTicket					  nextTicket = 1;
		std::map<RouteTicket, Ticket> tickets;
		std::vector<Route>			  inbox;
		std::uint64_t				  tick = 0;
		std::uint32_t				  heldInARow = 0;
		RouteStats					  counts;

		// The slice's.
		std::vector<Route>	   running; // by ticket
		std::vector<Route>	   ended;
		std::vector<RouteTurn> turns;
		bool				   hasRun = false;
		RouteTicket			   nextTurn = kNoRouteTicket;
	};

} // namespace nav::globe
