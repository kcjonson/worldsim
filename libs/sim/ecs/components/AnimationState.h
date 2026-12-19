#pragma once

#include <string>

namespace ecs {

	/// Per-entity animation clock. `clip` is the motion clip the entity last played and `phase` the
	/// position in its cycle, wrapped to [0,1). DynamicEntityRenderSystem picks the clip from what the
	/// entity is doing, starts a new one at phase 0, and advances it by distance walked or by time.
	struct AnimationState {
		std::string clip;
		float		phase = 0.0F;
	};

} // namespace ecs
