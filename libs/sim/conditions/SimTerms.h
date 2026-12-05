#pragma once

#include "MoodTerms.h"
#include "QueryTerms.h"

#include <assets/ConditionConfig.h>
#include <assets/Entries.h>
#include <assets/TraitRegistry.h>

#include <span>
#include <string>
#include <vector>

namespace conditions {

	class ConditionVocabulary;

	/// The names the sim's owned symbol sets take from the behavior library and the thought config.
	struct SimNames {
		/// The library's chain ids, by index, which current_task takes.
		std::span<const std::string> chainIds;
		/// The library's need ids, which need takes, and with the thought type ids mood_cause.
		std::span<const std::string> needIds;
		std::span<const std::string> thoughtTypeIds;
		/// The library's low-mood behaviors, which affinity and in_a_row take.
		std::span<const NamedBehavior> lowMoodBehaviors;
		/// The library's query ids, by index, which count_of takes.
		std::span<const std::string> queryIds;
		/// The query facts, each a term on `target`.
		std::span<const FactTerm> facts;
	};

	/// Build the vocabulary the sim answers: declare `config`, provide every term the sim has (colonist, mood, nearby,
	/// query, and time terms, with trait names from `traits` and the owned names in `names`), and freeze it. Returns every
	/// refusal; empty means it is ready to parse.
	[[nodiscard]] std::vector<std::string>
	buildSimVocabulary(ConditionVocabulary& vocabulary, const assets::ConditionConfig& config, const assets::TraitRegistry& traits, const SimNames& names);

	/// `library`'s behaviors that hold a `<lowMood>`, by their full ids and indices.
	[[nodiscard]] std::vector<NamedBehavior> lowMoodBehaviorsOf(const assets::EntryLibrary& library);

} // namespace conditions
