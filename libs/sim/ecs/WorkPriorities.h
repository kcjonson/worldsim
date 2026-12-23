#pragma once

// The player's work table: for each colonist and each row of it (EntryLibrary::workRows), forbidden or how much it is
// favoured. Only what the player set is kept; a row with nothing set reads the nearest row above it that has something,
// and with nothing set there either it is on, at the middle value.
//
// A column is named by its colonist, or kEveryone. Everyone's holds what a newcomer starts from, and every write to it is
// made to each colonist's too.
//
// `rows` is EntryLibrary::workRows. A row's handle is good for one load of the config, as the world is: anything that
// outlives it (a save, a url) names the row by its id (EntryLibrary::findWorkRow).
//
// See /docs/design/game-systems/colonists/work-priorities.md.

#include "EntityID.h"
#include "components/WorkPriorities.h"

#include <assets/Entries.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace ecs {

	class World;

	/// The Everyone column, wherever a colonist's id names a column. No entity has this id.
	inline constexpr EntityID kEveryone = std::numeric_limits<EntityID>::max();

	// --- Settings, as the player reads them ---

	inline constexpr WorkPrioritySetting kWorkForbidden{.value = 0, .forbidden = true};

	/// On, at the shown number `level`: 1, wanted first, to assets::kLowestWorkLevel (9).
	[[nodiscard]] WorkPrioritySetting workPriorityAt(int level);

	/// Simple mode's "on", and what a row nobody has set has: the middle value.
	[[nodiscard]] WorkPrioritySetting workPriorityOn();

	/// The number, 1 to 9, a setting shows as; none for a forbidden one.
	[[nodiscard]] std::optional<int> workLevelOf(const WorkPrioritySetting& setting);

	/// The points a setting is worth in the decision's score: none at the middle value, and none for a forbidden one, which
	/// only work he is finishing still has.
	[[nodiscard]] float workPriorityPoints(const WorkPrioritySetting& setting);

	/// The level below which a colonist goes to meet `need` by a row of the table set to `setting`: the need's seek level at
	/// the middle value, moved by the priority, never below its urgent one and never more than halfway from its seek level to
	/// full. 0, which no need falls below, for a forbidden row.
	[[nodiscard]] float seekLevelOf(const struct Need& need, const WorkPrioritySetting& setting);

	// --- Reading ---

	/// A cell.
	struct WorkPriority {
		WorkPrioritySetting setting;
		/// Set on this row itself, not read from a row above it or left as it began.
		bool setHere = false;
	};

	/// The cell of `column` and `row`. For Everyone it is what a newcomer would get; what the colonists have is
	/// sharedWorkPriority.
	[[nodiscard]] WorkPriority workPriorityOf(const World& world, EntityID column, assets::EntryHandle<assets::WorkRow> row);

	/// The rows forbidden in `column`, by index, in the table's order.
	[[nodiscard]] std::vector<uint32_t> forbiddenWorkRows(const World& world, EntityID column);

	/// Whether the rows under `row` differ from it in `column`: a parent cell's mixed marker. Never for a row with none
	/// under it.
	[[nodiscard]] bool
	branchIsMixed(const World& world, std::span<const assets::WorkRow> rows, EntityID column, assets::EntryHandle<assets::WorkRow> row);

	/// What the Everyone column shows: the setting every colonist has in `row` and in all the rows under it, or none where
	/// two of them differ, which is its mixed marker. With no colonists it is Everyone's own. A write to a colonist's column
	/// leaves Everyone's as it is, so after each is switched off this is off and workPriorityOf(kEveryone), a newcomer's
	/// start, is not, until settleWorkPriorities puts the two in step.
	[[nodiscard]] std::optional<WorkPrioritySetting>
	sharedWorkPriority(const World& world, std::span<const assets::WorkRow> rows, assets::EntryHandle<assets::WorkRow> row);

	/// Moves on every write below, and as a colonist joins or leaves, so what is drawn from the table is drawn again only
	/// then.
	[[nodiscard]] uint64_t workPrioritiesRevision(const World& world);

	// --- Writing. A column that is neither Everyone's nor a colony member's is left alone. ---

	/// Set `row`, and every row under it: what was set under it is forgotten. Its value is kept within 0 and
	/// assets::kTopWorkValue.
	void setWorkPriority(
		World&							 world,
		std::span<const assets::WorkRow> rows,
		EntityID						 column,
		assets::EntryHandle<assets::WorkRow> row,
		WorkPrioritySetting				 setting
	);

	/// Forget what was set on `row` itself, so it reads the rows above it again. What was set under it stays.
	void clearWorkPriority(
		World& world, std::span<const assets::WorkRow> rows, EntityID column, assets::EntryHandle<assets::WorkRow> row
	);

	/// Make column `to` the same as column `from`, forgetting what `to` had.
	void copyWorkPriorities(World& world, EntityID from, EntityID to);

	/// Make what is stored what the table shows: a row whose rows under it agree is set as they are, the deepest first, in
	/// `column` and in every colonist's when that is Everyone's; and Everyone's own column, which a newcomer starts from,
	/// takes each row the colonists agree on. The table does it after each change of the player's, and the colony as somebody
	/// joins it (joinColony), since those left may agree where one who has gone did not. Nothing while no row was ever set.
	void settleWorkPriorities(World& world, EntityID column);

	/// Forget every column, Everyone's too: the rows they name are of a config being replaced.
	void forgetWorkPriorities(World& world);

} // namespace ecs
