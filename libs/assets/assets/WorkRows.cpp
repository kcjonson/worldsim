#include "assets/WorkRows.h"

#include "assets/RecipeDef.h"

#include <algorithm>

namespace assets {

	namespace {

		template <typename Value>
		bool allows(const std::optional<Value>& asked, const std::optional<Value>& is) {
			return !asked.has_value() || asked == is;
		}

		bool fits(const WorkRowMatch& match, const WorkTask& task) {
			return allows(match.root, task.root) && allows(match.station, task.station) && allows(match.item, task.item) &&
				   allows(match.itemCategory, task.itemCategory) && (!match.cut.valid() || match.cut == task.cut) &&
				   (match.recipe.empty() || (task.recipe != nullptr && match.recipe == task.recipe->defName)) &&
				   (match.skill.empty() || (task.recipe != nullptr && match.skill == task.recipe->skillDefName));
		}

	} // namespace

	EntryHandle<WorkRow> workRowOf(const EntryLibrary& library, const WorkTask& task) {
		const WorkEntry& work = library.work[task.work.index];
		const auto		 match = std::ranges::find_if(work.rowMatches, [&](const WorkRowMatch& candidate) { return fits(candidate, task); });
		return match != work.rowMatches.end() ? match->row : work.category.handle;
	}

	EntryHandle<WorkRow> needRowOf(const EntryLibrary& library, NeedId need, EntryHandle<ChainEntry> chain) {
		const auto match = std::ranges::find_if(library.needRowMatches, [&](const NeedRowMatch& candidate) {
			return (!candidate.chain.valid() || candidate.chain == chain) && allows(candidate.need, std::optional(need));
		});
		return match != library.needRowMatches.end() ? match->row : EntryHandle<WorkRow>{};
	}

} // namespace assets
