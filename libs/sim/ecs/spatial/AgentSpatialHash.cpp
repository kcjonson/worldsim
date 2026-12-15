#include "AgentSpatialHash.h"

namespace ecs {

AgentSpatialHash::AgentSpatialHash(world::CellSize newCellSize)
    : cellSize(newCellSize) {}

void AgentSpatialHash::clear() {
    // Drop every cell so the map can't accumulate empty entries as agents move
    // across the world over a session. Agent counts are small, so the per-frame
    // rebuild cost is negligible.
    cells.clear();
}

void AgentSpatialHash::insert(EntityID e, world::WorldPoint position) {
    cells[world::WorldGrid::active().cell(position, cellSize)].push_back(e);
}

void AgentSpatialHash::queryNeighbors(world::WorldPoint center, float radius, std::vector<EntityID>& out) const {
    out.clear();
    for (const world::WorldCell& cell : world::WorldGrid::active().cellsNear(center, radius, cellSize)) {
        const auto it = cells.find(cell);
        if (it != cells.end()) {
            out.insert(out.end(), it->second.begin(), it->second.end());
        }
    }
}

} // namespace ecs
