#include "WorldEntityResolve.h"

namespace world_sim {

	const assets::PlacedEntity*
	resolveWorldEntity(const assets::PlacementExecutor& placement, const WorldEntitySelection& selection, world::ChunkCoordinate* indexedIn) {
		// The stored point is an exact copy of the placed entity's; a millimeter of slop is kept for a neighbour placed
		// again. Match on defName too so a same-spot stack of different assets never cross-resolves.
		constexpr float kMatchTolMeters = 0.001F;
		for (const assets::PlacementExecutor::PlacedHit& hit : placement.placedNear(selection.point, kMatchTolMeters)) {
			if (hit.entity->defName != selection.defName) {
				continue;
			}
			if (indexedIn != nullptr) {
				*indexedIn = hit.chunk;
			}
			return hit.entity;
		}
		return nullptr;
	}

} // namespace world_sim
