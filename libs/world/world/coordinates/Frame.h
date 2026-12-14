#pragma once

// A flat patch of a sheet around one anchor chunk, where ordinary flat maths is valid.
// docs/technical/world-coordinates.md section 4 is the design.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>

#include <cstdint>

namespace world {

	class Frame {
	  public:
		explicit Frame(ChunkCoordinate anchor);
		static Frame at(WorldPoint subject);

		bool reaches(WorldPoint point) const;

		glm::vec2		  meters(WorldPoint point) const;
		glm::dvec2		  metersExact(WorldPoint point) const;
		geometry::Vec2i64 millimeters(WorldPoint point) const; // frame millimetres, nearest, ties up

		WorldPoint point(glm::vec2 meters) const;
		WorldPoint point(glm::dvec2 meters) const;
		WorldPoint point(geometry::Vec2i64 frameMillimeters) const;

		geometry::Ring millimeters(const PointRing& ring) const;
		PointRing	   ring(const geometry::Ring& frameMillimeters) const;

	  private:
		WorldPoint::Nanometers fromAnchor(WorldPoint point) const;

		WorldPoint	 anchor;
		std::int64_t reachNanometers = 0;
	};

} // namespace world
