#pragma once

// A flat patch of the ground round the place it stands at, where ordinary flat maths is valid.
// docs/technical/world-coordinates.md section 4 is the design.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>

#include <cstdint>

namespace world {

	class Frame {
	  public:
		// Stands nowhere and reaches nothing, until another is put in its place.
		Frame() = default;
		// A chunk's own, standing at its middle.
		explicit Frame(ChunkCoordinate chunk);
		// Standing at a place, to the millimetre.
		static Frame at(WorldPoint place);
		// Standing at a chunk's north-west corner, where the ground measures what it keeps in a chunk from.
		static Frame atCorner(ChunkCoordinate chunk);

		bool reaches(WorldPoint point) const;

		glm::vec2		  meters(WorldPoint point) const;
		glm::dvec2		  metersExact(WorldPoint point) const;
		geometry::Vec2i64 millimeters(WorldPoint point) const; // frame millimetres, nearest, ties up

		WorldPoint point(glm::vec2 meters) const;
		WorldPoint point(glm::dvec2 meters) const;
		WorldPoint point(geometry::Vec2i64 frameMillimeters) const;

		geometry::Ring millimeters(const PointRing& ring) const;
		PointRing	   ring(const geometry::Ring& frameMillimeters) const;

		bool operator==(const Frame&) const = default;

	  private:
		WorldPoint::Nanometers fromAnchor(WorldPoint point) const;

		WorldPoint	 anchor; // on the millimetre lattice, so that every frame's millimetres are the same ones
		std::int64_t reachNanometers = 0;
	};

	// A point built from the millimetre point `vertex` (section 4, "Rounding is the same in every frame"): the vertex
	// plus `offsetMillimeters` rounded to the nearest millimetre, ties up. The offset is taken to the nanometre first,
	// as a world point would hold it, so an offset worked out in one frame's metres and one in another's, apart only by
	// those metres' rounding (well under a nanometre within a frame's reach), meet a tie the same way.
	geometry::Vec2i64 rounded(const geometry::Vec2i64& vertex, geometry::Vec2d offsetMillimeters);

	// Of a millimetre point pair, the second less the first, as double millimetres: exact.
	geometry::Vec2d differenceMillimeters(const geometry::Vec2i64& from, const geometry::Vec2i64& to);

} // namespace world
