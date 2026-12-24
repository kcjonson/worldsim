#pragma once

// A garment by itself (docs/technical/rendering/garment-slots.md, section 8): the cloth a standing figure would have on,
// seen from the front with nobody in it. The asset manager shows it, and it is how one lies on the ground.

#include "assets/ViewConfig.h"
#include "assets/figure/FigureDef.h"

#include <cedar/graphics/Color.h>
#include <cedar/vector/Types.h>

#include <cstdint>
#include <span>

namespace assets {

	/// `garment` in `colors` (garmentColors) as it is drawn at one of the detail levels of `figure`, the figure it fits:
	/// triangles with a colour a vertex, in metres, x right and y down, with its middle at the origin. A garment that is
	/// only a pack is seen from behind. Empty for a garment with nothing to draw.
	[[nodiscard]] cedar::TessellatedMesh buildGarmentPicture(
		const GarmentDef& garment, std::span<const cedar::Color> colors, const FigureDef& figure, uint8_t level, const ViewConfig& view
	);

} // namespace assets
