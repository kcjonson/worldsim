#pragma once

// Flat ground touching the planet at one place, where ordinary flat maths is valid
// (docs/technical/world-coordinates.md section 4).

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <globe/Frame.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>

#include <optional>

namespace world {

	class Frame {
	  public:
		// Stands nowhere and reaches nothing, until another is put in its place.
		Frame() = default;
		// A chunk's own, standing at its middle.
		explicit Frame(ChunkCoordinate chunk);
		// Standing at a place.
		static Frame at(const WorldPoint& place);

		// Whether the point is near enough to measure here: no farther off than the planet's radius.
		bool reaches(const WorldPoint& point) const;

		glm::vec2		  meters(const WorldPoint& point) const { return glm::vec2(metersExact(point)); }
		glm::dvec2		  metersExact(const WorldPoint& point) const { return globe().toMeters(point.place()); }
		geometry::Vec2i64 millimeters(const WorldPoint& point) const; // nearest

		WorldPoint point(glm::vec2 meters) const { return point(glm::dvec2(meters)); }
		WorldPoint point(glm::dvec2 meters) const { return globe().toPlace(meters); }
		WorldPoint point(geometry::Vec2i64 frameMillimeters) const { return globe().toPlace(frameMillimeters); }
		WorldPoint origin() const { return globe().origin(); }

		geometry::Ring millimeters(const PointRing& ring) const;
		PointRing	   ring(const geometry::Ring& frameMillimeters) const;

		// How far to turn a direction of this frame, from east toward south, for it to point the same way in `other`.
		double turnTo(const Frame& other) const;

		// Two that stand at the same place are the same.
		bool operator==(const Frame& other) const;

		const geometry::globe::Frame& globe() const { return flat.value(); }

	  private:
		explicit Frame(const geometry::globe::Frame& frame)
			: flat(frame) {}

		std::optional<geometry::globe::Frame> flat;
	};

	// The vertex plus an offset, rounded to the nearest millimetre, ties up. The offset is taken to the nanometre first, so one
	// worked out in two frames' metres, apart only by those metres' rounding, meets a tie the same way.
	geometry::Vec2i64 rounded(const geometry::Vec2i64& vertex, geometry::Vec2d offsetMillimeters);

	// The second less the first, exact.
	geometry::Vec2d differenceMillimeters(const geometry::Vec2i64& from, const geometry::Vec2i64& to);

} // namespace world
