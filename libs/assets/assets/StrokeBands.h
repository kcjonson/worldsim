#pragma once

// The one stroke helper placed items and walls draw their outlines with (walls-with-height 7.2): a closed band built in
// the plane it is given, never skewed afterwards.

#include <cedar/graphics/Color.h>
#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <span>

namespace assets {

	/// Appends a closed stroke of `width` centred on `ring` to `out`, bevelled at its joins.
	void appendClosedStroke(std::span<const glm::vec2> ring, cedar::Color color, float width, cedar::TessellatedMesh& out);

} // namespace assets
