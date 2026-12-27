#pragma once

#include "JoinedSearch.h"
#include "KindRoutes.h"

#include <nav/RouteQueue.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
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
		// Once there is an answer, and once only. `epochs.patches` is the version it is an answer on.
		std::optional<RouteAnswer> take(nav::RouteTicket ticket);

		void note(const GroundChanges& changes, const geometry::globe::Planet& planet);
		bool admit(std::uint32_t step);
		bool hasSearches() const { return !running.empty(); }
		void runSlice(const JoinedGround& ground, std::int64_t most);
		std::int64_t workSoFar() const { return work.load(std::memory_order_acquire); }
		// Work done for all of them together, which the slice pays for before any of them, or the ones after it.
		void owe(std::int64_t spent) { owed += spent; }

		bool holdsGrounds() const { return isHolding; }

	  private:
		struct Route {
			nav::RouteTicket ticket = nav::kNoRouteTicket;
			JoinedSearch	 search;
			bool			 hadTurn = false;
			std::uint64_t	 holdFrom = 0; // the first step it was still running after a turn
			std::uint64_t	 version = 0;  // once ended
		};
		struct Answered {
			RouteAnswer	  answer;
			std::uint64_t at = 0;
		};

		bool		takeTurn(std::size_t at, std::int64_t& left, const JoinedGround& ground);
		std::size_t firstFrom(nav::RouteTicket ticket) const;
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
		std::int64_t	   owed = 0;
	};

} // namespace prototype
