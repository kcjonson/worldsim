#pragma once

#include "../core/Vec2i64.h"
#include "../polygon/Polygon.h"
#include "../polygon/Region.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// The ground a brush passes over in one movement, as one polygon (docs/design/game-systems/world/drawing-system.md,
// Paint). Whole millimetres of one frame throughout.
//
// The pointer's path is what gets simplified as the drag goes. The ground swept so far is kept as the unions leave it,
// and the outline is simplified from that afresh each time, so its error is the same after a thousand steps as after one.

namespace geometry {

	enum class BrushShape : std::uint8_t { Circle, Square };

	// The brush round the origin, counter-clockwise: 32 corners on the circle, or a square along the axes.
	Ring brushOutline(BrushShape shape, std::int64_t widthMm);

	struct PaintedAreaArgs {
		BrushShape	 shape = BrushShape::Circle;
		std::int64_t widthMm = 0;
		std::int64_t pixelMm = 0; // setPixel
		// A corner this near an edge it is no end of counts as touching it.
		std::int64_t touchMm = 0;
		std::size_t	 maxPoints = 0;
	};

	struct PaintedOutline {
		// Counter-clockwise, and no corner within touchMm of an edge it is no end of.
		Ring ring;
		// The bare ground it goes round, too wide to be a miss, as the sweep left it: a field may have none.
		std::vector<Ring> holes;
		bool			  tooManyPoints = false;
	};

	class PaintedArea {
	  public:
		PaintedArea(const PaintedAreaArgs& args, const Vec2i64& press);

		// The brush goes straight from where it was to `point`. Once the ground painted has twice maxPoints corners it takes
		// no more, and the outline stays tooManyPoints.
		void moveTo(const Vec2i64& point);

		// How much ground one screen pixel covers from here on. The path is followed no closer than this, up to a 20th of the
		// width.
		void setPixel(std::int64_t pixelMm);

		// With the misses between its passes, up to a tenth of the brush's width, painted in. Worked out on each call, at about
		// the cost of a union.
		[[nodiscard]] PaintedOutline outline() const;

	  private:
		[[nodiscard]] RegionPolygon paintedTo(const Vec2i64& point) const;

		Ring		 brush;
		std::int64_t widthMm = 0;
		std::int64_t outlineToleranceMm = 0;
		std::int64_t leastPathToleranceMm = 0;
		std::int64_t pathToleranceMm = 0;
		std::int64_t gapMm = 0;	 // bare ground no wider than this is shut, whatever it leads to
		std::int64_t missMm = 0; // bare ground no wider than this all along is painted in
		std::int64_t touchMm = 0;
		std::size_t	 maxPoints = 0;

		RegionPolygon painted; // as far as `anchor`
		Vec2i64		  anchor;
		Vec2i64		  last;
		// The hull of where the pointer has been since `anchor`. The ground within a distance of a segment is convex, so the
		// hull is near enough to one exactly when every point is.
		Ring sinceAnchor;
		bool full = false;
	};

} // namespace geometry
