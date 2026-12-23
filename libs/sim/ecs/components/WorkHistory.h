#pragma once

#include <optional>
#include <vector>

namespace ecs {

	/// When a colonist last did each row's work. Written by WorkHistorySystem; one without it has done none.
	struct WorkHistory {
		/// By the row's index in EntryLibrary::workRows, on TimeSystem::simulationSeconds; none for work he has never done.
		std::vector<std::optional<double>> lastDoneAt;
	};

} // namespace ecs
