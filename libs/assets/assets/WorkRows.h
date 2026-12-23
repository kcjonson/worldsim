#pragma once

// Which row of the player's work table a task falls under. The rows are EntryLibrary::workRows (assets/config/work/):
// one flat list in display order, a row's branch the range from its index to WorkRow::branchEnd.
//
// Every colony work task falls under exactly one row: of the `<match>` elements that fit it, the narrowest, else the row
// its work entry's `category` names. Two matches are compared by what they name, in this order, and the first thing one
// names and the other doesn't decides: recipe, station, item, skill, root, itemCategory, cut. Two that name the same
// things with the same values are a load error, so none is ever left to chance. See
// /docs/technical/queries-and-chains.md (The work table's rows).

#include "assets/Entries.h"

#include <cstdint>
#include <optional>

namespace assets {

	struct RecipeDef;

	/// A piece of colony work, as the rows read it. What it has none of, or isn't known yet, stays empty, and no match
	/// naming that fits it.
	struct WorkTask {
		EntryHandle<WorkEntry>	work;
		/// What the work is for: the kind of its root goal.
		std::optional<WorkRoot> root;
		/// The definition of the station its root goal is at, and the recipe being made there.
		std::optional<uint32_t> station;
		const RecipeDef*		recipe = nullptr;
		/// The item carried, or that the cut gives, and its category.
		std::optional<uint32_t>		item;
		std::optional<ItemCategory> itemCategory;
		/// The kind of cut, for work that cuts: the mark kind the thing being cut names.
		EntryHandle<MarkEntry> cut;
	};

	/// The row `task` falls under; always a row, for a work entry of `library`.
	[[nodiscard]] EntryHandle<WorkRow> workRowOf(const EntryLibrary& library, const WorkTask& task);

	/// The row a need's chain falls under, for the needs the table lists (recreation): a match naming the chain before one
	/// naming the need. None for every other need: eating is no row.
	[[nodiscard]] EntryHandle<WorkRow> needRowOf(const EntryLibrary& library, NeedId need, EntryHandle<ChainEntry> chain);

} // namespace assets
