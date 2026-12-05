#pragma once

// What a condition asks of the query engine: `count_of(query)`, and a fact of the behavior's drawn target read as a term
// (`distance(target)`). The queries depend on the conditions (a query row's `when`), so the conditions reach the engine
// only through this, which the decision implements with its evaluator and hands a condition in its context. A condition
// asked with none reads both Unknown. See /docs/technical/queries-and-chains.md (Low-mood behaviors).

#include <cstdint>
#include <optional>

namespace conditions {

	struct ConditionContext;

	class QueryAccess {
	  public:
		QueryAccess() = default;
		QueryAccess(const QueryAccess&) = delete;
		QueryAccess& operator=(const QueryAccess&) = delete;
		virtual ~QueryAccess() = default;

		/// The candidates of the library's query at index `query` that survive its exclusions, for the context's colonist;
		/// none when the count cannot be made (an exclusion on a fact nothing answers). Must not allocate once warm.
		[[nodiscard]] virtual std::optional<uint32_t> count(uint32_t query, const ConditionContext& context) = 0;

		/// Fact `fact` (its index in assets::kFacts) of the target the context's behavior drew, as its query weighed it; none
		/// with no target drawn, or a target of a kind the fact does not read. Must not allocate once warm.
		[[nodiscard]] virtual std::optional<double> targetFact(uint16_t fact, const ConditionContext& context) = 0;
	};

} // namespace conditions
