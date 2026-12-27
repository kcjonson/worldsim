#include "WorkBook.h"

#include <algorithm>
#include <map>

namespace prototype {

	namespace {

		// What is under way of one kind of work, step by step.
		struct Load {
			double each; // a step's budget
			double most; // that may be under way
			double under = 0.0;

			// Gives the share of what may be.
			double begin(Step steps, std::int64_t work) {
				under = std::max(0.0, under - each * static_cast<double>(steps)) + static_cast<double>(work);
				return under / most;
			}
		};

	} // namespace

	WorkSums sumWork(const Budgets& budgets, const std::vector<PatchRecord>& patches, const std::vector<SliceRecord>& slices) {
		WorkSums   sums;
		const auto wrong = [&](std::string what) {
			++sums.faultCount;
			if (sums.faults.size() < 3) {
				sums.faults.push_back(std::move(what));
			}
		};
		const auto isLate = [&](const char* what, Step startedAt, Step dueAt, Step landedAt, Step needed) {
			const std::string name = std::string(what) + " begun at step " + std::to_string(startedAt);
			if (dueAt < startedAt + needed) {
				wrong(name + " was due at " + std::to_string(dueAt) + ", and its work takes " + std::to_string(needed));
			}
			if (landedAt < dueAt) {
				wrong(name + " landed at " + std::to_string(landedAt) + ", before it was due at " + std::to_string(dueAt));
			}
			return dueAt > startedAt + needed;
		};

		std::map<Step, Counted> begun;
		for (const PatchRecord& patch : patches) {
			const Counted all{
				.grounds = patch.grounds,
				.solids = patch.solids,
				.removals = patch.removals,
				.chunks = patch.chunksIn + patch.chunksOut,
				.hasStructure = patch.structures > 0
			};
			sums.givenLonger += isLate("a patch", patch.startedAt, patch.dueAt, patch.landedAt, budgets.stepsFor(all)) ? 1 : 0;
			Counted& step = begun[patch.startedAt];
			step.grounds += all.grounds - patch.urgentGrounds;
			step.solids += all.solids - patch.urgentSolids;
			step.removals += all.removals;
			step.chunks += all.chunks;
		}
		const auto loadOf = [](std::int64_t each, Step steps) {
			return Load{.each = static_cast<double>(each), .most = static_cast<double>(each) * steps};
		};
		constexpr double kRounding = 1.0e-9;
		Load			 grounds = loadOf(budgets.grounds, budgets.span);
		Load			 solids = loadOf(budgets.solids, budgets.span);
		Load			 removals = loadOf(budgets.removals, budgets.span);
		Load			 chunks = loadOf(budgets.chunks, budgets.span);
		Step			 before = 0;
		for (const auto& [step, work] : begun) {
			sums.mostBegun.grounds = std::max(sums.mostBegun.grounds, work.grounds);
			sums.mostBegun.solids = std::max(sums.mostBegun.solids, work.solids);
			sums.mostBegun.removals = std::max(sums.mostBegun.removals, work.removals);
			sums.mostBegun.chunks = std::max(sums.mostBegun.chunks, work.chunks);
			const Step	 passed = step - before;
			const double share = std::max(
				{grounds.begin(passed, work.grounds), solids.begin(passed, work.solids), removals.begin(passed, work.removals),
				 chunks.begin(passed, work.chunks)}
			);
			before = step;
			sums.mostUnderWay = std::max(sums.mostUnderWay, share);
			if (share > 1.0 + kRounding) {
				wrong("at step " + std::to_string(step) + " the patches under way are " + std::to_string(share) + " of what the budgets allow");
			}
		}

		std::map<Step, std::int64_t> searched;
		for (const SliceRecord& slice : slices) {
			isLate("a turn of the search", slice.startedAt, slice.dueAt, slice.landedAt, budgets.stepsForSearch(slice.work));
			searched[slice.startedAt] += slice.work;
		}
		Load search = loadOf(budgets.search, budgets.searchTurn);
		before = 0;
		for (const auto& [step, work] : searched) {
			const double share = search.begin(step - before, work);
			before = step;
			sums.mostSearchUnderWay = std::max(sums.mostSearchUnderWay, share);
			if (share > 1.0 + kRounding) {
				wrong("at step " + std::to_string(step) + " the searches under way are " + std::to_string(share) + " of what the budget allows");
			}
		}
		return sums;
	}

} // namespace prototype
