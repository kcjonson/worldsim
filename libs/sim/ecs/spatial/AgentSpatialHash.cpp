#include "AgentSpatialHash.h"

#include <iterator>

namespace ecs {

AgentSpatialHash::AgentSpatialHash(world::CellSize newCellSize)
    : cellSize(newCellSize) {}

void AgentSpatialHash::clear() {
    // A cell no agent stood in since the last clear goes; the rest keep their storage for this rebuild. The map holds
    // only cells occupied in the last two rebuilds, so it can't accumulate as agents roam the world.
    std::erase_if(cells, [](const auto& cell) { return cell.second.empty(); });
    for (auto& [cell, agents] : cells) {
        agents.clear();
    }
}

void AgentSpatialHash::insert(EntityID e, world::WorldPoint position) {
    cells[world::WorldGrid::active().cell(position, cellSize)].push_back(e);
}

void AgentSpatialHash::queryNeighbors(world::WorldPoint center, float radius, std::vector<EntityID>& out) const {
    out.clear();
    world::WorldGrid::active().cellsNear(center, radius, cellSize, nearCells);
    for (const world::WorldCell& cell : nearCells) {
        const auto it = cells.find(cell);
        if (it != cells.end()) {
            out.insert(out.end(), it->second.begin(), it->second.end());
        }
    }
}

} // namespace ecs
