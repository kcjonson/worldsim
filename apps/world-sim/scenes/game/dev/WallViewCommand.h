#pragma once

// /api/dev/wall-view (walls-with-height 10.3): view=short|full shows built walls short or at full height, as the
// gameplay bar's wall view button does. The same names read the view back in /api/state?what=walls.

#include <world/rendering/WallView.h>

#include <optional>
#include <string>

namespace world_sim {

	/// A wall view's name in the dev API.
	[[nodiscard]] const char* wallViewName(worldview::WallLook look);

	struct WallViewAnswer {
		/// The view named; none when the request names no view there is.
		std::optional<worldview::WallLook> look;
		/// The 400's message, naming every view, when there is none.
		std::string refusal;
		/// The ok answer's fields: the view set, by name.
		std::string fields;
	};

	/// The wall-view verb's answer to its `view` parameter.
	[[nodiscard]] WallViewAnswer parseWallViewCommand(const std::string& view);

} // namespace world_sim
