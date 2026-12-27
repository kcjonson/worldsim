#pragma once

// OpeningDrawing - the one opening drawer (walls-with-height 7.4). Every door and window drawing goes through it: the
// door and window tool's placement ghost and every committed opening. It builds triangles with per-vertex colours in
// metres of the frame it is given, which the caller projects to the screen and draws with one drawTriangles. Every edge of
// it that is not cut under its outline is a ramp of alpha a pixel wide at the density it is given (walls-with-height 7.9),
// so it is smooth drawn at that density with no coverage from the renderer.

#include <assets/ConstructionRegistry.h>
#include <cedar/graphics/Color.h>
#include <cedar/math/Types.h>
#include <cedar/vector/Types.h>

#include <array>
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

	struct OpeningElevationArgs {
		/// The opening on a wall's face between its sill and its head, in metres on the screen: its base from one
		/// jamb to the other, then its top back again. A parallelogram: the top is the base moved up the face.
		std::array<cedar::Vec2, 4> face{};
		OpeningLook				   look;
		assets::OpeningStyle	   style;
		/// The face's tone (walls-with-height 6): every colour of the drawing is multiplied by it.
		float tone = 1.0F;
		float pixelsPerMeter = 1.0F;
	};

	/// Appends the elevation: the plan drawing's parts stood up on the face, with a window's frame as wide above and
	/// below its glass as at its sides. A face with no width or height appends nothing.
	void appendOpeningElevation(const OpeningElevationArgs& args, cedar::TessellatedMesh& mesh);

} // namespace worldview
