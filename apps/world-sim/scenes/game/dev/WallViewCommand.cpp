#include "scenes/game/dev/WallViewCommand.h"

namespace world_sim {

	const char* wallViewName(worldview::WallLook look) {
		switch (look) {
			case worldview::WallLook::ShortWalls:
				return "short";
			case worldview::WallLook::FullHeight:
				return "full";
		}
		return "";
	}

	WallViewAnswer parseWallViewCommand(const std::string& view) {
		std::string names;
		for (const worldview::WallLook look : worldview::kWallLooks) {
			if (view == wallViewName(look)) {
				return {.look = look, .fields = ",\"view\":\"" + view + "\""};
			}
			names += std::string(names.empty() ? "" : ", ") + wallViewName(look);
		}
		return {.refusal = "wall-view: view='" + view + "' is not a wall view (" + names + ")"};
	}

} // namespace world_sim
