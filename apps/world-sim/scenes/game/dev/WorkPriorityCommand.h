#pragma once

// The player's work table (ecs/WorkPriorities.h) for the dev server: /api/dev/work-priority sets a cell, and
// /api/state?what=work-priorities reads the table. A cell is said as the number it shows, 1 to 9, or "forbid".

#include <string>

namespace assets {
	struct EntryLibrary;
}
namespace ecs {
	class World;
}

namespace world_sim {

	/// Set the cell of `colonist` (a colony member's id, or "everyone") and `row` (a row's id) to `setting`: 1 to 9, "on" for
	/// the middle, "forbid", or "inherit" to give it back to the row above. The message of the 400, nothing set; empty when
	/// it was.
	std::string
	setWorkPriorityNamed(ecs::World& world, const assets::EntryLibrary& library, const std::string& colonist, const std::string& row, const std::string& setting);

	/// `{"revision","rows":[{"id","label","depth"}],"columns":[{"colonist","name","set":{row:cell},"rows":{row:cell}}]}`, the
	/// table's order kept. "set" is what the player set in the column and "rows" what every row comes to. Everyone's column
	/// comes first: those are what a newcomer starts from, and its "shared" is what the colonists have, "mixed" where a row
	/// or one under it differs between two of them.
	std::string workPrioritiesJson(const ecs::World& world, const assets::EntryLibrary& library);

} // namespace world_sim
