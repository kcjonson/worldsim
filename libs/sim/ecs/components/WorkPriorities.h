#pragma once

#include <assets/Entries.h>

#include <vector>

namespace ecs {

	/// What a cell of the work table is set to: off, or a value from 0 to assets::kTopWorkValue, more being wanted sooner.
	struct WorkPrioritySetting {
		int value = 0; // 0 when forbidden, so two forbidden settings are the same
		bool forbidden = false;

		friend bool operator==(const WorkPrioritySetting&, const WorkPrioritySetting&) = default;
	};

	/// One column of the player's work table: a colonist's, or Everyone's. Read and written through ecs/WorkPriorities.h. An
	/// entity without one has nothing set.
	struct WorkPriorities {
		struct SetRow {
			assets::EntryHandle<assets::WorkRow> row;
			WorkPrioritySetting					 setting;
		};
		/// The rows the player set, in the table's order.
		std::vector<SetRow> setRows;
		/// What every row comes to, by its index: its own setting, else that of the nearest row above it that has one. Empty
		/// while nothing is set.
		std::vector<WorkPrioritySetting> settings;
	};

} // namespace ecs
