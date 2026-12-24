#pragma once

#include "../EntityID.h"

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <unordered_map>
#include <vector>

namespace ecs {

// Dynamic spatial hash for moving agents, keyed by the active grid's cells (WorldGrid::cell), so its cells and
// their neighbours wrap with the sheet. Rebuilt each frame: clear() empties every cell, then every agent is
// re-inserted at its new position. A cell keeps its storage while agents stand in it and goes at the first clear
// after a rebuild left it empty, so the map holds only cells occupied in the last two rebuilds (it cannot
// accumulate empty cells as agents roam the world).
class AgentSpatialHash {
  public:
    explicit AgentSpatialHash(world::CellSize cellSize);

    // Empty every cell, and drop those the last rebuild left empty.
    void clear();

    // Insert agent at position into the hash.
    void insert(EntityID e, world::WorldPoint position);

    // Append all candidate entity ids from cells within `radius` of `center` into out (cleared first), cell by
    // cell north to south and west to east from the centre's cell, each cell's in the order they went in. May
    // include ids slightly outside radius; the caller is responsible for exact distance checks.
    void queryNeighbors(world::WorldPoint center, float radius, std::vector<EntityID>& out) const;

  private:
    world::CellSize cellSize;
    std::unordered_map<world::WorldCell, std::vector<EntityID>> cells;
    // queryNeighbors' cells, kept so each query reuses their storage.
    mutable std::vector<world::WorldCell> nearCells;
};

} // namespace ecs
