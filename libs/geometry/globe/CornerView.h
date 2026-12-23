#pragma once

#include "../core/Vec2i64.h"
#include "PlacePredicates.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// The cube that places lie on, seen from straight over one of its corners. The three faces that meet there are in view,
// none hides any of another, and each looks flat, so left stays left and a line that keeps to one face stays straight.
// That lets the flat tests answer for places: exactly, over the edges and the corner too, and over a pole, which is only
// the middle of a face.
//
// A view is skewed, not to scale. It says how things lie, never how far apart they are.

namespace geometry::globe {

	class CornerView {
	  public:
		// A view with both ends of every line together on one of its faces. Once lines are split at cube edges, there is
		// always one when no two of the ends are a sixth of the way round the planet apart. There is none when they need two
		// opposite faces.
		static std::optional<CornerView> showing(const Planet& planet, std::span<const Segment> lines);

		bool shows(const Place& place) const;

		// Whole numbers in the view, up to twice the radius. Each stands for one place, and each place in view has its own.
		// Counter-clockwise in them, by a positive cross product, is counter-clockwise on the ground seen from above.
		Vec2i64 flat(const Place& place) const;

		// Back from flat, for a point in view.
		Place place(const Vec2i64& point) const;

	  private:
		using Signs = std::array<std::int64_t, 3>;

		CornerView(const Planet& planet, const Signs& signs)
			: radius(planet.radiusMillimeters()),
			  signs(signs) {}

		static Signs signsOf(std::size_t view);

		std::int64_t radius;
		Signs		 signs; // 1 or -1 for each axis: which of its two faces is in view
	};

} // namespace geometry::globe
