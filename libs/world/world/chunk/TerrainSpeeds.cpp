#include "world/chunk/TerrainSpeeds.h"

#include "world/chunk/ChunkManager.h"
#include "world/chunk/RenderTiles.h"
#include "world/chunk/TerrainPolygonQuery.h"

#include <core/Vec2i64.h>

namespace world {

	Surface drawnSurfaceAt(const Chunk& chunk, cedar::Vec2 meters) {
		const SurfaceFieldParams params = SurfaceFieldTunables::get().params(chunk.worldSeed());
		return evaluateSurfaceField(chunk.renderTiles(), tilePointOf(meters.x, meters.y), params).surface;
	}

	TerrainSpeeds::TerrainSpeeds(const ChunkManager& chunks, SurfaceSpeedModifiers landModifiers, float wadingModifier)
		: chunks(chunks), landModifiers(landModifiers), wadingModifier(wadingModifier) {}

	float TerrainSpeeds::speedModifierAt(cedar::Vec2 meters) const {
		const Chunk* chunk = chunks.getChunk(worldToChunk({meters.x, meters.y}));
		if (chunk == nullptr || !chunk->isReady()) {
			return 1.0F;
		}
		if (TerrainPolygonQuery(chunk->terrainPolygons()).isInsideWater(geometry::quantize(meters))) {
			return wadingModifier;
		}
		return landModifiers[static_cast<std::size_t>(drawnSurfaceAt(*chunk, meters))];
	}

} // namespace world
