#pragma once

#include "JoinedSearch.h"
#include "KindRoutes.h"

#include <nav/RouteQueue.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// The animals' route queue, over two meshes. It is KindRoutes' order of things: turns of nav::kRouteQuantum, first turns
// first, and whatever a change may have touched begins again. Versions are JoinedGround's in place of a mesh's epochs.

namespace prototype {

	class JoinedRoutes {
	  public:
		using IsComing = std::function<bool(const geometry::globe::Place&)>;

		explicit JoinedRoutes(std::uint64_t mostHeldSteps)
			: mostHeldSteps(mostHeldSteps) {}

		// Only whether both ends can be stood on is answered at once. Reads both meshes, and not the seam.
		nav::RouteTicket request(const JoinedGround& ground, const JoinedArgs& ask, const IsComing& isComing);
		// Once there is an answer, and once only. `epochs.patches` is the version it is an answer on: the one its search was done
		// on, which can be some way back by the time its work is paid for.
		std::optional<RouteAnswer> take(nav::RouteTicket ticket);

		void note(const GroundChanges& changes, const geometry::globe::Planet& planet);
		bool admit(std::uint32_t step);
		// Returns the work it did.
		std::int64_t runSlice(const JoinedGround& ground, std::int64_t most);
		std::int64_t workSoFar() const { return work.load(std::memory_order_acquire); }
		// Work done for all of them together, outside of runSlice.
		void count(std::int64_t spent) { work.fetch_add(spent, std::memory_order_release); }

		// Gates that came or went, by their spots. Whichever search has looked for gates there starts again. Between slices, or in one's
		// place.
		void noteGates(const std::vector<geometry::globe::PlainVector3>& moved);

		// What the searches have done since the last call. Not while a slice runs.
		WorkTally takeTally() { return std::exchange(tally, {}); }

		bool		holdsGrounds() const { return isHolding; }
		std::size_t runningCount() const { return running.size(); }
		// The oldest version that an answer not handed out names. Not while a slice runs.
		std::uint64_t oldestNamed() const;

	  private:
		struct Route {
			nav::RouteTicket ticket = nav::kNoRouteTicket;
			JoinedSearch	 search;
			bool			 hadTurn = false;
			std::uint64_t	 holdFrom = 0; // the first step it was still running after a turn
		};
		struct Answered {
			RouteAnswer	  answer;
			std::uint64_t at = 0;
		};

		bool			   takeTurn(std::size_t at, std::int64_t& left, const JoinedGround& ground);
		std::size_t		   firstFrom(nav::RouteTicket ticket) const;
		static RouteAnswer answerOf(const Route& route);

		std::uint64_t			  mostHeldSteps;
		std::atomic<std::int64_t> work = 0;

		nav::RouteTicket					 nextTicket = 1;
		std::map<nav::RouteTicket, Answered> answers;
		std::vector<Route>					 inbox;
		std::uint64_t						 tick = 0;
		bool								 isHolding = false;

		// The slice's.
		std::vector<Route> running; // by ticket
		std::vector<Route> ended;
		nav::RouteTicket   nextTurn = nav::kNoRouteTicket;
		WorkTally		   tally;
	};

} // namespace prototype
