#include "scenes/game/dev/WallViewCommand.h"

namespace world_sim {

	WallViewAnswer parseWallViewCommand(const std::string& view) {
		std::string names;
		for (const worldview::WallLook look : worldview::kWallLooks) {
			if (view == worldview::wallViewName(look)) {
				return {.look = look, .fields = ",\"view\":\"" + view + "\""};
			}
			names += std::string(names.empty() ? "" : ", ") + worldview::wallViewName(look);
		}
		return {.refusal = "wall-view: view='" + view + "' is not a wall view (" + names + ")"};
	}

} // namespace world_sim
