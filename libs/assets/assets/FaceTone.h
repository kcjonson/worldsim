#pragma once

// The tone of a side face, a placed item's or a wall's (docs/technical/rendering/walls-with-height.md, section 6).

#include "assets/ViewConfig.h"

#include <glm/vec2.hpp>

namespace assets {

	/// What a side face's colours are multiplied by, from its outward normal's plan bearing and the view config's anchors.
	[[nodiscard]] float faceTone(glm::vec2 outwardNormal, const ViewConfig& config);

} // namespace assets
