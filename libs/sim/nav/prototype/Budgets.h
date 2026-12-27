#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

// How much of each kind of work goes with a step of play, and when what was begun has to land.
//
// A step is what the runner calls a variant for: a 50 ms tick of play, whatever its speed, or one frame of the game as it is
// today. A variant needn't know which.

namespace prototype {

	using Step = std::uint32_t;

	struct Counted {
		std::int64_t grounds = 0;
		std::int64_t solids = 0;
		std::int64_t removals = 0;
		std::int64_t chunks = 0;
		bool		 hasStructure = false;
		// Of those, for colonists about to be without ground, which goes in whatever the budget.
		std::int64_t urgentGrounds = 0;
		std::int64_t urgentSolids = 0;
	};

	struct Budgets {
		// For each step.
		std::int64_t grounds = 0;
		std::int64_t solids = 0;
		std::int64_t removals = 0;
		std::int64_t chunks = 0; // coming or going, of sparse ground
		std::int64_t search = 0; // units of the path search's work

		// A patch may be for several steps: it is given the budgets of all of them, and lands when they are over.
		Step span = 1;
		// The same for a turn of the search. A length of its own, because a mesh changed in place waits for the turn to end and one
		// with versions doesn't.
		Step searchTurn = 1;
		// How long a search that runs over steps may hold ground back (RouteQueue::kMostHeldTicks).
		Step mostHeldSteps = 0;
		bool isByFrame = false;

		// Three frames' worth in every tick, which is what the game does at 1x and 60 frames a second.
		static constexpr Budgets ofPlay() {
			return {.grounds = 3, .solids = 96, .removals = 384, .chunks = 3, .search = 54'000, .span = 4, .searchTurn = 4, .mostHeldSteps = 80};
		}
		// NavFeedBudget, RouteQueue, and one patch a frame, which the next frame waits for.
		static constexpr Budgets ofGame() {
			return {
				.grounds = 1, .solids = 32, .removals = 128, .chunks = 1, .search = 18'000, .span = 1, .searchTurn = 1, .mostHeldSteps = 240,
				.isByFrame = true
			};
		}

		// Steps from the beginning of a patch to its landing. What an urgent ground brings over the budget takes longer, and a
		// wall waits for no more than its own work.
		Step stepsFor(const Counted& work) const {
			if (isByFrame) {
				return 1;
			}
			const auto stepsOf = [](std::int64_t count, std::int64_t each) { return each > 0 ? (count + each - 1) / each : 0; };
			const std::int64_t needed = std::max<std::int64_t>(
				{1, stepsOf(work.grounds, grounds), stepsOf(work.solids, solids), stepsOf(work.removals, removals), stepsOf(work.chunks, chunks)}
			);
			return static_cast<Step>(work.hasStructure ? needed : std::max<std::int64_t>(needed, span));
		}
		Step stepsForSearch(std::int64_t work) const {
			return isByFrame ? 1 : static_cast<Step>(std::max<std::int64_t>(1, (work + search - 1) / search));
		}
	};

} // namespace prototype
