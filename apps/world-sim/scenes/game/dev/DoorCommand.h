#pragma once

// Doors for the dev server (docs/technical/doors.md): /api/dev/door sets one, and /api/state?what=doors reads them all.

#include <string>

namespace construction {
	class ConstructionWorld;
}

namespace ecs {
	class DoorSystem;
}

namespace world_sim {

	/// Set door `id` (an opening's, as what=doors gives it) to `setting`: ordinary, always-open, or locked-closed. The
	/// message of the 400, nothing set; empty when it was.
	std::string setDoorNamed(construction::ConstructionWorld& world, const std::string& id, const std::string& setting);

	/// `{"settingVersion","doors":[{"id","wall","entity","x","y","built","setting","state"}]}`, every door, built or not, in the
	/// order they were placed. x and y are the middle of the doorway, in metres from the landing. The state is open or closed,
	/// and null for a door with none: a blueprint.
	std::string doorsJson(const construction::ConstructionWorld& world, const ecs::DoorSystem& doors);

} // namespace world_sim
