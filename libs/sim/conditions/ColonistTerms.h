#pragma once

#include <assets/ConditionConfig.h>
#include <assets/TraitRegistry.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace conditions {

	class ConditionVocabulary;

	/// need(id) (0-100), attribute(kind) (0-20), trait(id), current_task(kind), mid_craft and asleep, from the
	/// colonist's own components. need takes the behavior library's need ids `needIds`, and trait the ids in `traits`.
	/// current_task takes a chain id of `chainIds` (the behavior library's chains, by index), or a task group from
	/// `config`, which lists chain ids. Refusals go to `errors`.
	void provideColonistTerms(
		ConditionVocabulary&		   vocabulary,
		const assets::ConditionConfig& config,
		const assets::TraitRegistry&   traits,
		std::span<const std::string>   chainIds,
		std::span<const std::string>   needIds,
		std::vector<std::string>&	   errors
	);

} // namespace conditions
