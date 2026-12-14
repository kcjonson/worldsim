#include "world/chunk/TerrainSpeeds.h"

#include "world/chunk/ChunkManager.h"

namespace world {

	TerrainSpeeds::TerrainSpeeds(const ChunkManager& chunks, SurfaceSpeedModifiers modifiers)
		: chunks(chunks), modifiers(modifiers) {}

	float TerrainSpeeds::speedModifierAt(cedar::Vec2 meters) const {
		const TileData* tile = chunks.tileAt({meters.x, meters.y});
		return tile != nullptr ? modifiers[static_cast<std::size_t>(tile->surface)] : 1.0F;
	}

} // namespace world
