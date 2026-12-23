#pragma once

// A garment's cut drawings wrapped onto a posed figure (docs/technical/rendering/garment-slots.md, sections 3 to 5).
// What a slot lies on is only the point a place on its template is at.

#include "assets/ViewProjection.h"
#include "assets/figure/FigureDef.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

namespace assets {

	struct ClothWrapArgs {
		const ClothCut& cut;
		size_t			firstRow = 0; ///< of the grid: a part wears its own rows of a slot
		size_t			rowCount = 0;
		bool			mirrored = false;
		/// Where a place on a side's template is in the world. x a little past a side's edge is on the other side, and
		/// a point runs on, left to right and top to bottom, as the cloth seen from outside does (the other way across
		/// when `mirrored`).
		std::function<glm::vec3(SlotSide, glm::vec2)> place;
		ViewProjection								  view;
		std::span<const cedar::Color>				  colors; ///< the garment's, as worn
		bool										  keepFarSide = false;
	};

	/// A convex piece of cloth on the screen, in view metres.
	struct ClothPatch {
		std::vector<glm::vec2> ring;
		cedar::Color		   color;
	};

	struct WrappedCloth {
		std::vector<ClothPatch>				nearSide; ///< what faces the viewer, in painting order
		std::vector<ClothPatch>				farSide;  ///< what faces away, if kept
		std::vector<std::vector<glm::vec2>> hulls;	  ///< round the near side of each big shape in each row
		std::vector<std::vector<glm::vec2>> lines;	  ///< the drawn edges on the near side
	};

	/// Wraps some rows of a cut slot. The surface is asked for the grid's corners alone: what is inside a cell is
	/// between its four, so two pieces that share an edge go on sharing it.
	[[nodiscard]] WrappedCloth wrapCloth(const ClothWrapArgs& args);

} // namespace assets
