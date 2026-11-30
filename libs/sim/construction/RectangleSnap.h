#pragma once

// RectangleSnap
//
// The rectangle tool's corner snap and the rectangle two corners span (building-
// construction D13). Pure logic. Rule order, first that applies wins: Alt returns the
// raw cursor; then an existing foundation corner, then an existing foundation edge, through
// the snap engine's own queries and radii (nearestFoundationCorner, nearestFoundationEdge), so
// this tool and the freeform tool land on existing geometry alike; then the pointer, with the
// second corner's two sides rounded to the length increment from the first corner while Round
// lengths is on. There is no grid.

#include "ConstructionWorld.h"
#include "DrawingAids.h"

#include <math/Types.h>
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
		::Foundation::Vec2 point{0.0F, 0.0F};
		RectangleSnapKind  kind = RectangleSnapKind::None;
	};

	/// Snaps one corner of the rectangle. The radii and the length increment come from
	/// `snapping`; rounding follows `aids.roundLengths`. `firstCorner` is the corner already
	/// placed, from which the second corner's sides round; none while placing the first.
	[[nodiscard]] RectangleCornerSnap snapRectangleCorner(
		const ConstructionWorld&		  world,
		const assets::SnappingConfig&	  snapping,
		const DrawingAids&				  aids,
		::Foundation::Vec2				  cursor,
		std::optional<::Foundation::Vec2> firstCorner,
		bool							  freeform
	);

	struct RectangleShape {
		geometry::Ring ring;				 // (left, bottom) first, counter-clockwise, millimetres
		float		   widthMeters = 0.0F;	 // along x
		float		   depthMeters = 0.0F;	 // along y
		std::string	   label;				 // "4 m x 3 m"
	};

	/// The axis-aligned rectangle spanned by two corners (world metres), or nothing when
	/// either side is not longer than 1 mm. The label rounds each side to the millimetre
	/// and prints it without trailing zeros.
	[[nodiscard]] std::optional<RectangleShape>
	rectangleFromCorners(::Foundation::Vec2 firstCorner, ::Foundation::Vec2 secondCorner);

} // namespace construction
