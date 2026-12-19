#pragma once

// The ground gates of the dev verbs that build or spawn, as the 400's message: empty when the
// ground takes the thing. No nav system wired (headless) takes any foundation or wall; validity is
// owned elsewhere there.

#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ecs {
	class NavigationSystem;
}

namespace world_sim {

	class PlacementSystem;

	/// The foundation verb's: the whole closed footprint `pts`, interior included, is buildable
	/// (NavigationSystem::isAreaBuildableOnceCleared: placed obstacles become clear tasks; water, a ford, and
	/// ground no mover has meshed refuse), the same gate as the foundation tool.
	std::string foundationGroundRefusal(const ecs::NavigationSystem* navigation, const std::vector<world::WorldPoint>& pts);

	/// The walls verb's: every segment of the chain `pts` is buildable ground (NavigationSystem::
	/// isLineBuildableOnceCleared: what stands on it is the host foundation's to clear; water, a ford, and
	/// ground no mover has meshed refuse), the same gate as the wall tool, hosted or freestanding.
	std::string wallChainGroundRefusal(const ecs::NavigationSystem* navigation, const std::vector<world::WorldPoint>& pts);

	/// The spawn verb's, for `def` at `at` turned `turnQuanta`. A station, storage, or furniture def with no <parts>
	/// (rule 14) is refused by name. A placed item (a parts def: a station, storage, or any
	/// other furniture) goes where the placement tool would set it up (PlacementSystem::refusalAt: never a ford or an unbuilt
	/// foundation, nor into another item's body or clearance or a wall's band);
	/// anything else, a tree, a reed, or a loose item, goes on clear ground (isValidPosition), a ford
	/// included, since putting it there builds nothing. With no nav system nothing is taken.
	std::string spawnGroundRefusal(
		const PlacementSystem& placement, const ecs::NavigationSystem* navigation, const std::string& def, world::WorldPoint at, uint32_t turnQuanta
	);

	/// Why nothing is put down at `at`, starting at the point and without the verb: empty on a face of
	/// the nav mesh that is neither water nor a placed obstacle (isValidPosition), a ford included.
	/// Water, a placed obstacle, ground no mover has meshed, and having no nav system all refuse.
	std::string putDownRefusal(const ecs::NavigationSystem* navigation, world::WorldPoint at);

	/// The teleport and colonist verbs', for a mover put at `at`: putDownRefusal, except that ground
	/// no mover has meshed takes him, since his own limit meshes it at once.
	std::string moverGroundRefusal(const ecs::NavigationSystem* navigation, world::WorldPoint at);

} // namespace world_sim
