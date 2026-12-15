#include "world/chunk/TerrainSpeeds.h"

#include "world/chunk/ChunkManager.h"
#include "world/chunk/RenderTiles.h"
#include "world/chunk/TerrainPolygonQuery.h"
#include "world/coordinates/Frame.h"

namespace world {

	Surface drawnSurfaceAt(const Chunk& chunk, cedar::Vec2 meters) {
		const SurfaceFieldParams params = SurfaceFieldTunables::get().params(chunk.worldSeed());
		return evaluateSurfaceField(chunk.renderTiles(), tilePointOf(meters.x, meters.y), params).surface;
	}

	TerrainSpeeds::TerrainSpeeds(const ChunkManager& chunks, SurfaceSpeedModifiers landModifiers, float wadingModifier)
		: chunks(chunks), landModifiers(landModifiers), wadingModifier(wadingModifier) {}

	float TerrainSpeeds::speedModifierAt(WorldPoint point) const {
		const Chunk* chunk = chunks.getChunk(point.chunk());
		if (chunk == nullptr || !chunk->isReady()) {
			return 1.0F;
		}
		if (TerrainPolygonQuery(chunk->terrainPolygons()).isInsideWater(Frame(chunk->coordinate()).millimeters(point))) {
			return wadingModifier;
		}
		// The render tiles are addressed by play-frame tile until the chunk comes off it (world-coordinates.md 13,
		// steps 13 and 16).
		return landModifiers[static_cast<std::size_t>(drawnSurfaceAt(*chunk, offset(WorldPoint{}, point)))];
	}

} // namespace world
