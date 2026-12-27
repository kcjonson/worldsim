#pragma once

#include "Budgets.h"
#include "KindSearch.h"
#include "MeshVariant.h"
#include "VersionCounts.h"
#include "VersionReads.h"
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
//     newest version as it lands. A way that is closed there, or has less room than its walker needs, is asked again on that
//     one, up to kMostRestarts times; after that it is handed out as it is. One that is still open is handed out, though
//     there may be a shorter one by now.
//   - Where it found no way and something that could open one has landed since it began, it is asked once more.
//   - The searches waiting are dealt out to whichever threads have no turn. A turn lands at the step its counted work gives
//     it, and until then its thread counts as taken, done or not.
//   - It never holds ground back.

namespace prototype {

	// How often something has landed that could open a way: a wall or a tree gone, a door, or new ground.
	class Openings {
	  public:
		// Of a batch and the chunks with it. Animals have sparse ground too, so what is new to colonists needn't be to them.
		void note(const Batch& batch, bool isGroundNewToAnimals, bool hasChunksIn);

		std::uint64_t countFor(Traveller who) const { return who == Traveller::Colonist ? forColonists : forAnimals; }

	  private:
		std::uint64_t forColonists = 0;
		std::uint64_t forAnimals = 0;
	};

	class VersionRoutes {
	  public:
		struct Args {
			Budgets	   budgets;
			WaitClock& waits;
			bool	   isColonistsFirst = false; // before animals', in who gets a turn and within one
			std::function<geometry::nav::BeliefFilter(Traveller)>					beliefOf;
			std::function<std::uint64_t(Traveller)>									openingsFor; // up to the newest version
			std::function<bool(const RouteRequest&, const geometry::globe::Place&)> isComing;
		};
		explicit VersionRoutes(Args args);
		~VersionRoutes();

		static constexpr std::uint32_t kMostRestarts = 8;

		void ask(const RouteRequest& route, const MeshVersion& newest) { ask(route, newest, 0, false); }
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
		const SearchCounts&		 counts() const { return counted; }

	  private:
		static constexpr std::size_t kSearchers = 3;

		struct Search {
			RouteRequest				route;
			geometry::globe::KindSearch search;
			std::vector<std::int32_t>	goalIndices; // in the request's goals, of those searched for
			bool						isGoalComing = false;
			bool						hadTurn = false;
			std::uint32_t				restarts = 0;
			bool						isNoWayAgain = false; // asked once more, having found none
			MeshVersion					on;					  // from its first turn
			std::uint64_t				openings = 0;		  // that `on` has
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
			std::int64_t work = 0; // granted, and once it has landed what it took
			std::size_t	 searcher = 0;
			bool		 hasLanded = false;
		};

		void		 ask(const RouteRequest& route, const MeshVersion& newest, std::uint32_t restarts, bool isNoWayAgain);
		void		 beginOn(Search& search, const MeshVersion& newest) const;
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
		SearchCounts					 counted;
	};

} // namespace prototype
