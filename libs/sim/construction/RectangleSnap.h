#pragma once

// RectangleSnap
//
// The rectangle tool's corner snap and the rectangle two corners span (building-
// construction D13). Pure logic. Rule order, first that applies wins: Alt returns the
// raw cursor; then an existing foundation corner, then an existing foundation edge, through
// the snap engine's own queries and radii (nearestFoundationCorner, nearestFoundationEdge), so
// this tool and the freeform tool land on existing geometry alike; then the pointer, with the
// second corner's two sides rounded to the length increment from the first corner while Round
// lengths is on. Every millimetre it takes and returns is in the millimetres of `frame`, the tool's.

#include "ConstructionWorld.h"
#include "DrawingAids.h"

#include <world/coordinates/Frame.h>

#include <cedar/math/Types.h>
#include <polygon/Polygon.h>

#include <optional>
#include <string>

namespace assets {
	struct SnappingConfig;
}

namespace construction {

	enum class RectangleSnapKind {
		None,	 // the pointer: Alt, the first corner, or Round lengths off
		Vertex,	 // an existing foundation corner
		Edge,	 // a point on an existing foundation edge
		Rounded, // the pointer, the sides from the first corner rounded to the length increment
	};

	struct RectangleCornerSnap {
		::cedar::Vec2	  point{0.0F, 0.0F}; // `placed` in frame metres, for the preview
		RectangleSnapKind kind = RectangleSnapKind::None;
		// The frame millimetre point a click places, built from the stored geometry it snapped to (a corner,
		// an edge's start plus the rounded foot, the first corner plus the rounded sides), so the same in every frame.
		geometry::Vec2i64 placed;
	};

	/// Snaps one corner of the rectangle. The radii and the length increment come from
	/// `snapping`; rounding follows `aids.roundLengths`. `firstCorner` is the corner already
	/// placed (a millimetre point), from which the second corner's sides round; none while placing the first.
	[[nodiscard]] RectangleCornerSnap snapRectangleCorner(
		const ConstructionWorld&		  world,
		const world::Frame&				  frame,
		const assets::SnappingConfig&	  snapping,
		const DrawingAids&				  aids,
		::cedar::Vec2				  cursor,
		std::optional<geometry::Vec2i64>  firstCorner,
		bool							  freeform
	);

	struct RectangleShape {
		geometry::Ring ring;				 // (left, bottom) first, counter-clockwise, frame millimetres
		float		   widthMeters = 0.0F;	 // along x
		float		   depthMeters = 0.0F;	 // along y
		std::string	   label;				 // "4 m x 3 m"
	};

	/// The axis-aligned rectangle spanned by two corners (frame millimetres), or nothing when
	/// either side is not longer than 1 mm. The label prints each side without trailing zeros.
	[[nodiscard]] std::optional<RectangleShape> rectangleFromCorners(const geometry::Vec2i64& firstCorner, const geometry::Vec2i64& secondCorner);

	/// `drawn` put beside the foundations round it (ConstructionWorld::fittedRectangle), its sides measured there.
	[[nodiscard]] RectangleShape rectangleBeside(const ConstructionWorld& world, const world::Frame& frame, const RectangleShape& drawn, bool turns);

} // namespace construction
