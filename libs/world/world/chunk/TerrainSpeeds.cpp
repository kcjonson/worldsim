#include "world/chunk/TerrainSpeeds.h"

#include "world/chunk/ChunkManager.h"
#include "world/chunk/RenderTiles.h"
#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldGrid.h"

namespace world {

	Surface drawnSurfaceAt(const Chunk& chunk, WorldPoint point) {
		// The render tiles are numbered by the chunk's whole tiles from the landing: the point's metres in the chunk
		// find its tile there, and the chunk's corner tile is added in integers.
		const glm::dvec2 inChunk = Frame(chunk.coordinate()).metersExact(point);
		TilePoint		 at = tilePointOf(inChunk.x, inChunk.y);
		at.x += static_cast<int64_t>(chunk.coordinate().column()) * kChunkSize;
		at.y += static_cast<int64_t>(chunk.coordinate().row()) * kChunkSize;
		const SurfaceFieldParams params = SurfaceFieldTunables::get().params(chunk.worldSeed());
		return evaluateSurfaceField(chunk.renderTiles(), at, params, landWarpLattices(chunk.worldGrid(), params)).surface;
	}

	TerrainSpeeds::TerrainSpeeds(const ChunkManager& chunks, SurfaceSpeedModifiers landModifiers, float wadingModifier)
		: chunks(chunks), landModifiers(landModifiers), wadingModifier(wadingModifier) {}

	float TerrainSpeeds::speedModifierAt(WorldPoint point) const {
		const Chunk* chunk = chunks.getChunk(heldChunkOf(point));
		if (chunk == nullptr || !chunk->isReady()) {
			return 1.0F;
		}
		if (chunk->isInsideWater(point)) {
			return wadingModifier;
		}
		return landModifiers[static_cast<std::size_t>(drawnSurfaceAt(*chunk, point))];
	}

} // namespace world
