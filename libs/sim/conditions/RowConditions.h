#pragma once

// The `when` of every `<satisfiedBy>`, `<rate>`, `<idle>`, query, and `<lowMood>` row of the behavior library, parsed once
// at load against the condition vocabulary. The decision, the query evaluator, and the needs' decay look a row's
// condition up when the library is wired and ask it for the creature; a row whose condition is false or Unknown does not
// apply. A `<lowMood>`'s rows are the one place `target` is bound: the behavior's drawn target. See
// /docs/technical/queries-and-chains.md (Data rule, Low-mood behaviors).

#include "Condition.h"
#include "TermSignature.h"
#include "TermValue.h"

#include <assets/Entries.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace conditions {

	class ConditionVocabulary;
	struct RowConditionsLoad;

	/// The most rows of one query that may carry a condition: an evaluation holds which of them apply in one word.
	inline constexpr std::size_t kMaxConditionalQueryRows = 64;

	/// Parse every row condition of `library` against `vocabulary`, which must be frozen and outlive the result. Each
	/// condition that does not parse (a term or a name the vocabulary lacks, a type that does not fit) is one error
	/// naming the file, the entry, the row, and the column, as is a query with more than kMaxConditionalQueryRows
	/// conditional rows. Two `<satisfiedBy>` rows of one need, or two `<idle>` rows of one behavior, whose conditions
	/// are exact negations of each other are one warning naming both. A `<lowMood>` `<weight>` or `<requires>` row naming
	/// `target` in a behavior with no `<target>` is an error, since it could only read Unknown, as is an `<ends when>` row
	/// naming it at all (an end is asked of the colonist alone at each decision), and a `per` that is not one term
	/// answering a Number. A term reading the query engine
	/// (ConditionVocabulary::queryUse: `count_of`, a fact) in any row outside a `<lowMood>` is an error, since only a
	/// `<lowMood>`'s rows are asked with the engine, as is a fact applied to anything but `target` in a `<lowMood>`'s rows.
	/// A `<do>` step's `when` is asked of the creature alone as the step is reached, so one naming `target` is an error.
	[[nodiscard]] RowConditionsLoad compileRowConditions(const assets::EntryLibrary& library, const ConditionVocabulary& vocabulary);

	/// Whether `first` and `second`, parsed by one vocabulary, are exact negations of each other: one is `not` of the
	/// other, or both are one comparison of the same two operands with complementary operators (`<` and `>=`, `<=` and
	/// `>`, `==` and `!=`). Nothing else counts, however equivalent.
	[[nodiscard]] bool exactNegations(const Condition& first, const Condition& second);

	class RowConditions {
	  public:
		/// The conditions of a library with no entries.
		RowConditions() = default;

		/// Whether these are the conditions compiled from a library of `library`'s shape: the same queries, creatures'
		/// needs (their `<satisfiedBy>` and `<rate>` rows), and behaviors, each with the same rows, a condition exactly
		/// where a row has a `when`, and no query with more than kMaxConditionalQueryRows conditional rows. What wires a
		/// library with its conditions checks this in every build.
		[[nodiscard]] bool compiledFrom(const assets::EntryLibrary& library) const;

		/// The condition of fact row `row` (its index in QueryEntry::rows) of the query at `query` in the library; none
		/// for a row without one.
		[[nodiscard]] std::optional<uint32_t> ofQueryRow(std::size_t query, std::size_t row) const { return found(queryRows, query, row); }

		/// The condition of `<satisfiedBy>` row `row` of need `need` (its index in CreatureEntry::needs) of the creature
		/// at `creature` in the library.
		[[nodiscard]] std::optional<uint32_t> ofSatisfiedBy(std::size_t creature, std::size_t need, std::size_t row) const {
			return creature < satisfiedByRows.size() ? found(satisfiedByRows[creature], need, row) : std::nullopt;
		}

		/// The condition of `<drains>` `<rate>` row `row` of need `need` (its index in CreatureEntry::needs) of the
		/// creature at `creature` in the library.
		[[nodiscard]] std::optional<uint32_t> ofRate(std::size_t creature, std::size_t need, std::size_t row) const {
			return creature < rateRows.size() ? found(rateRows[creature], need, row) : std::nullopt;
		}

		/// The condition of `<idle>` row `row` of the behavior at `behavior` in the library.
		[[nodiscard]] std::optional<uint32_t> ofIdle(std::size_t behavior, std::size_t row) const { return found(idleRows, behavior, row); }

		/// The condition of the `<changeClothes>` row of the behavior at `behavior` in the library.
		[[nodiscard]] std::optional<uint32_t> ofChangeClothes(std::size_t behavior) const {
			return behavior < changeClothesRows.size() ? changeClothesRows[behavior] : std::nullopt;
		}

		/// The condition of `<weight>` row `row` of the behavior at `behavior`'s `<lowMood>`; none for a `per` row.
		[[nodiscard]] std::optional<uint32_t> ofLowMoodWeight(std::size_t behavior, std::size_t row) const {
			return found(lowMoodWeightRows, behavior, row);
		}

		/// The term a `per` row names (one term answering a Number), of `<weight>` row `row` of the behavior at
		/// `behavior`'s `<lowMood>`, for number(); none for a `when` row.
		[[nodiscard]] std::optional<uint32_t> perOfLowMoodWeight(std::size_t behavior, std::size_t row) const {
			return found(lowMoodPerTerms, behavior, row);
		}

		/// The condition of `<requires>` row `row` of the behavior at `behavior`'s `<lowMood>`.
		[[nodiscard]] std::optional<uint32_t> ofLowMoodRequirement(std::size_t behavior, std::size_t row) const {
			return found(lowMoodRequirementRows, behavior, row);
		}

		/// The condition of `<ends when>` row `row` (its index in LowMoodEntry::endsWhen) of the behavior at `behavior`'s
		/// `<lowMood>`.
		[[nodiscard]] std::optional<uint32_t> ofLowMoodEnd(std::size_t behavior, std::size_t row) const {
			return found(lowMoodEndRows, behavior, row);
		}

		/// The `when` of step `step` of the chain at `chain` in the library, a `<do>` that has one; none for any other step.
		[[nodiscard]] std::optional<uint32_t> ofChainStep(std::size_t chain, std::size_t step) const { return found(chainStepRows, chain, step); }

		/// A condition these compiled, as parsed, for the load's checks that read what a row names.
		[[nodiscard]] const Condition& condition(uint32_t compiledIndex) const { return compiled[compiledIndex]; }

		/// Whether the row applies: its condition is true of the context's creature, with the context's target bound as
		/// `target`. False and Unknown both say no, so a `<requires>` that is Unknown fails and a `<weight>` that is
		/// Unknown is not applied. Does not allocate.
		[[nodiscard]] bool holds(uint32_t condition, const ConditionContext& context) const;

		/// The condition's value for the context's creature, Unknown told apart from false. Does not allocate.
		[[nodiscard]] Truth truthOf(uint32_t condition, const ConditionContext& context) const;

		/// The value of a `per` row's term (perOfLowMoodWeight) for the context's creature; none when it is Unknown. Does
		/// not allocate.
		[[nodiscard]] std::optional<double> number(uint32_t per, const ConditionContext& context) const;

	  private:
		friend RowConditionsLoad compileRowConditions(const assets::EntryLibrary& library, const ConditionVocabulary& vocabulary);

		using Rows = std::vector<std::optional<uint32_t>>;

		template <typename Value>
		[[nodiscard]] static std::optional<Value>
		found(const std::vector<std::vector<std::optional<Value>>>& table, std::size_t entry, std::size_t row) {
			return entry < table.size() && row < table[entry].size() ? table[entry][row] : std::nullopt;
		}

		const ConditionVocabulary*	   vocabulary = nullptr;
		std::vector<Condition>		   compiled;
		std::vector<Rows>			   queryRows;
		std::vector<std::vector<Rows>> satisfiedByRows;
		std::vector<std::vector<Rows>> rateRows;
		std::vector<Rows>			   idleRows;
		/// One a behavior: its `<changeClothes>` row's.
		Rows changeClothesRows;
		/// One entry per chain, a row per step.
		std::vector<Rows> chainStepRows;

		/// One entry per behavior; an entry is empty for a behavior with no `<lowMood>`. A `per` term is compiled beside
		/// the conditions, its root a Number term.
		std::vector<Rows> lowMoodWeightRows;
		std::vector<Rows> lowMoodPerTerms;
		std::vector<Rows> lowMoodRequirementRows;
		std::vector<Rows> lowMoodEndRows;
	};

	struct RowConditionsLoad {
		RowConditions			 conditions;
		std::vector<std::string> errors;
		/// For the caller to log once the whole config has loaded.
		std::vector<std::string> warnings;
	};

} // namespace conditions
