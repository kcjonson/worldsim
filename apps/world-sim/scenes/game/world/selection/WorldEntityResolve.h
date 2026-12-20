#pragma once

// A world entity selection carries no id, so what it names is found again by its definition and point: the selection
// outline, and the selection panel's order button, both ask it, and both have nothing to show once the thing is gone.

#include "SelectionTypes.h"

#include <assets/placement/PlacementExecutor.h>
#include <world/chunk/ChunkCoordinate.h>

namespace world_sim {

	/// The placed entity of `selection`'s definition standing at its point; null when it is gone (felled, cleared, its
	/// chunk unloaded). `indexedIn`, when given, is set to the chunk whose index holds it.
	[[nodiscard]] const assets::PlacedEntity* resolveWorldEntity(
		const assets::PlacementExecutor& placement, const WorldEntitySelection& selection, world::ChunkCoordinate* indexedIn = nullptr
	);

} // namespace world_sim
