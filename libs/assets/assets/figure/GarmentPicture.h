#pragma once

// A garment by itself (docs/technical/rendering/garment-slots.md, section 8): the cloth a standing figure would have on,
// seen from the front with nobody in it. The asset manager shows it, and it is how one lies on the ground.

#include "assets/ViewConfig.h"
#include "assets/figure/FigureDef.h"

#include <cedar/graphics/Color.h>
#include <cedar/graphics/Rect.h>
#include <cedar/vector/Types.h>

#include <cstdint>
#include <span>
#include <string>

namespace assets {

	class AssetRegistry;

	/// `garment` in `colors` (garmentColors) as it is drawn at one of the detail levels of `figure`, the figure it fits:
	/// triangles with a colour a vertex, in metres, x right and y down, with its middle at the origin. A garment that is
	/// only a pack is seen from behind. Empty for a garment with nothing to draw.
	[[nodiscard]] cedar::TessellatedMesh buildGarmentPicture(
		const GarmentDef& garment, std::span<const cedar::Color> colors, const FigureDef& figure, uint8_t level, const ViewConfig& view
	);

	/// The picture of `garment` made of `material`, or of its usual one for an empty name, for a ui that shows it at one
	/// size: as large as fits `box`, in its middle and in its units, ready for Primitives::drawTriangles. It is cut at the
	/// detail level nearest the size it comes out at, `pixelScale` device pixels a unit of `box`, and never one coarser than
	/// the reference level, where outlines, collars, and cuffs begin. Built on each call, so a caller keeps it. Empty for a name
	/// that is no garment def, or one with nothing to draw.
	[[nodiscard]] cedar::TessellatedMesh
	fittedGarmentPicture(AssetRegistry& registry, const std::string& garment, const std::string& material, const cedar::Rect& box, float pixelScale);

} // namespace assets
