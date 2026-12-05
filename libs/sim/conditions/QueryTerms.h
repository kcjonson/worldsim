#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace conditions {

	class ConditionVocabulary;

	/// A query fact as the vocabulary names it: its name, its index in assets::kFacts, and whether the sim answers it.
	struct FactTerm {
		std::string_view name;
		uint16_t		 fact = 0;
		bool			 answered = false;
	};

	/// Declare each of `facts` as a term of its name taking a target and answering a Number (`distance(target)`), unless
	/// the conditions files declare it, and answer each answered one through the context's query engine
	/// (ConditionContext::queries) as a fact of the drawn target. Fill the owned set "query" with `queryIds` (the library's
	/// queries' full ids) and answer `count_of(query)` through the same engine. Declare before the vocabulary is frozen;
	/// refusals go to `errors`.
	void provideQueryTerms(
		ConditionVocabulary& vocabulary, std::span<const std::string> queryIds, std::span<const FactTerm> facts, std::vector<std::string>& errors
	);

} // namespace conditions
