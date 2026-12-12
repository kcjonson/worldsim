#pragma once

// OpeningDrawing - the one opening drawer (walls-with-height 7.4). Every door and window drawing goes through it: the
// door and window tool's placement ghost and every committed opening. It builds triangles with per-vertex colours in
// world metres, which the caller projects to the screen and draws with one drawTriangles. Every edge of it that is not cut under its
// outline is a ramp of alpha a pixel wide at the density it is given (walls-with-height 7.9), so it is smooth drawn at that density with no
// coverage from the renderer.

#include <assets/ConstructionRegistry.h>
#include <cedar/graphics/Color.h>
#include <cedar/math/Types.h>
#include <cedar/vector/Types.h>

#include <span>

namespace worldview {

	enum class OpeningKind { Door, Window };

	struct OpeningLook {
		OpeningKind		  kind = OpeningKind::Door;
		cedar::Color color;		   // the frame's: the material's, or the ghost's validity tint
		float			  alpha = 1.0F;	   // scales the whole drawing
		float			  outlineWidthPixels = 0.0F;
	};

	struct OpeningPlanArgs {
		std::span<const cedar::Vec2> footprint; // four corners in metres, two along the wall and two across it
		OpeningLook						  look;
		assets::OpeningStyle			  style;
		float							  pixelsPerMeter = 1.0F; // screen pixels a metre, which line widths are given in
	};

	/// Appends the plan drawing over the footprint: a door's leaf, jambs, and seam, or a window's frame, glass, and
	/// mullions. A footprint without four corners appends nothing.
	void appendOpeningPlan(const OpeningPlanArgs& args, cedar::TessellatedMesh& mesh);

} // namespace worldview
