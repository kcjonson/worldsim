#pragma once

// What makes a thing that doesn't move hold the chunks under it (docs/technical/world-coordinates.md section 9). A
// mover holds by its ranges (ChunkHolds::holdAsMover); everything else holds through this one component, the chunks its
// footprint box covers, so having one is what holding is. Written only through setChunkHolder.

#include <world/chunk/ChunkHold.h>

#include <glm/vec2.hpp>

namespace ecs {

	/// A box round an entity's Location, in metres east and south of it, holding the chunks it covers widened by
	/// `marginMeters` each side. The margin is kept apart so a built foundation can drop its site's scan reach.
	struct Footprint {
		glm::vec2 lower{0.0F, 0.0F};
		glm::vec2 upper{0.0F, 0.0F};
		float	  marginMeters = 0.0F;

		bool operator==(const Footprint&) const = default;
	};

	struct ChunkHolder {
		world::HoldKind kind = world::HoldKind::Building;
		Footprint		footprint;

		bool operator==(const ChunkHolder&) const = default;
	};

} // namespace ecs
