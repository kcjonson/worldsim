#pragma once

#include "Budgets.h"
#include "KindSearch.h"
#include "MeshVariant.h"
#include "Worker.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

// The path searches of variant two (VersionMesh.h), on several threads that share one budget. It goes by the rules of
// KindRoutes, with these differences:
//
//   - A search ends on the version it began on, and nothing done to the mesh meanwhile stops it. Its answer is held against the
//     newest version as it lands, and asked again only where a triangle on its way isn't there as it was.
//   - The searches waiting are dealt out to whichever threads have no turn. A turn lands at the step its counted work gives
//     it, and until then its thread counts as taken, done or not.
//   - It never holds ground back.

namespace prototype {

	using MeshVersion = std::shared_ptr<const geometry::globe::KindMesh>;

	class VersionRoutes {
	  public:
		struct Args {
			Budgets	   budgets;
			WaitClock& waits;
			bool	   isColonistsFirst = false; // before animals', in who gets a turn and within one
			std::function<geometry::nav::BeliefFilter(Traveller)>				  beliefOf;
			std::function<bool(const RouteRequest&, const geometry::globe::Place&)> isComing;
		};
		explicit VersionRoutes(Args args);
		~VersionRoutes();

		void ask(const RouteRequest& route, const MeshVersion& newest, std::uint32_t restarts = 0);
		// Lands the turns that are due.
		void land(Step step, const MeshVersion& newest);
		// Begins what the budget has room for.
		void begin(Step step, const MeshVersion& newest);
		// All of them, to the end.
		void settle(const MeshVersion& newest);

		std::vector<RouteReply>	 takeAnswers() { return std::exchange(ready, {}); }
		std::vector<SliceRecord> takeSlices() { return std::exchange(slices, {}); }
		// The versions its searches are done with, for whoever frees them.
		std::vector<MeshVersion> takeLeft() { return std::exchange(leftBehind, {}); }
		bool					 isIdle() const;

	  private:
		static constexpr std::size_t kSearchers = 3;

		struct Search {
			RouteRequest				route;
			geometry::globe::KindSearch search;
			std::vector<std::int32_t>	goalIndices; // in the request's goals, of those searched for
			bool						isGoalComing = false;
			bool						hadTurn = false;
			std::uint32_t				restarts = 0;
			MeshVersion					on; // from its first turn
		};
		struct Searcher {
			std::deque<Search>		   searches; // whose turn is next first
			std::vector<Search>		   ended;
			std::int64_t			   granted = 0;
			std::atomic<std::int64_t>  work = 0;
			std::optional<SliceRecord> turn;
			Worker					   worker;
		};
		// What is under way of the budget, as WorkBook.h adds it up.
		struct Load {
			Step		 step = 0;
			std::int64_t work = 0;
		};
		struct Charge {
			Step		 step = 0;
			std::int64_t work = 0;		// granted, and once it has landed what it took
			std::size_t	 searcher = 0;
			bool		 hasLanded = false;
		};

		void		 run(Searcher& searcher) const;
		void		 serve(std::deque<Search>& queue, std::int64_t& left, Searcher& searcher) const;
		bool		 isDue(Searcher& searcher, Step step);
		void		 collect(Searcher& searcher, const MeshVersion& newest);
		void		 answer(Search& search, const MeshVersion& newest);
		Load		 with(const Load& load, const Charge& charge) const;
		std::int64_t underWay(Step step);

		Args							 args;
		std::deque<Search>				 waiting;
		std::array<Searcher, kSearchers> searchers;
		Load							 before; // of the turns landed that no other came before
		std::deque<Charge>				 charges;
		std::vector<RouteReply>			 ready;
		std::vector<SliceRecord>		 slices;
		std::vector<MeshVersion>		 leftBehind;
	};

} // namespace prototype
