#pragma once

// The `when` of every `<satisfiedBy>`, `<idle>`, and query row of the behavior library, parsed once at load against
// the condition vocabulary. The decision and the query evaluator look a row's condition up when the library is wired
// and ask it for the deciding creature; a row whose condition is false or Unknown does not apply.
// See /docs/technical/queries-and-chains.md (Data rule).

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

	/// Parse every row condition of `library` against `vocabulary`, which must be frozen and outlive the result. Each
	/// condition that does not parse (a term or a name the vocabulary lacks, a type that does not fit) is one error
	/// naming the file, the entry, the row, and the column.
	[[nodiscard]] RowConditionsLoad compileRowConditions(const assets::EntryLibrary& library, const ConditionVocabulary& vocabulary);

	class RowConditions {
	  public:
		/// The conditions of a library no row of which has one.
		RowConditions() = default;

		/// The condition of fact row `row` (its index in QueryEntry::rows) of the query at `query` in the library; none
		/// for a row without one.
		[[nodiscard]] std::optional<uint32_t> ofQueryRow(std::size_t query, std::size_t row) const { return found(queryRows, query, row); }

		/// The condition of `<satisfiedBy>` row `row` of need `need` (its index in CreatureEntry::needs) of the creature
		/// at `creature` in the library.
		[[nodiscard]] std::optional<uint32_t> ofSatisfiedBy(std::size_t creature, std::size_t need, std::size_t row) const {
			return creature < satisfiedByRows.size() ? found(satisfiedByRows[creature], need, row) : std::nullopt;
		}

		/// The condition of `<idle>` row `row` of the behavior at `behavior` in the library.
		[[nodiscard]] std::optional<uint32_t> ofIdle(std::size_t behavior, std::size_t row) const { return found(idleRows, behavior, row); }

		/// Whether the row applies: its condition is true of the context's creature. False and Unknown both say no. Does
		/// not allocate.
		[[nodiscard]] bool holds(uint32_t condition, const ConditionContext& context) const;

	  private:
		friend RowConditionsLoad compileRowConditions(const assets::EntryLibrary& library, const ConditionVocabulary& vocabulary);

		using Rows = std::vector<std::optional<uint32_t>>;

		[[nodiscard]] static std::optional<uint32_t> found(const std::vector<Rows>& table, std::size_t entry, std::size_t row) {
			return entry < table.size() && row < table[entry].size() ? table[entry][row] : std::nullopt;
		}

		const ConditionVocabulary*	   vocabulary = nullptr;
		std::vector<Condition>		   compiled;
		std::vector<Rows>			   queryRows;
		std::vector<std::vector<Rows>> satisfiedByRows;
		std::vector<Rows>			   idleRows;
	};

	struct RowConditionsLoad {
		RowConditions			 conditions;
		std::vector<std::string> errors;
	};

} // namespace conditions
