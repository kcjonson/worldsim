#pragma once

// The tone of a side face, a placed item's or a wall's (docs/technical/rendering/walls-with-height.md, section 6).

#include "assets/ViewConfig.h"

#include <glm/vec2.hpp>

namespace assets {

	/// What a side face's colours are multiplied by, from the plan bearing of its outward normal (y down the screen,
	/// bearing clockwise from north): the view config's anchors, written for the light at toneReferenceAzimuthDegrees
	/// and turned with the light; linear in bearing between neighbouring anchors, and a bearing before the first or
	/// after the last takes that anchor's tone.
	[[nodiscard]] float faceTone(glm::vec2 outwardNormal, const ViewConfig& config);

} // namespace assets
