#pragma once

// A flat patch of a sheet around one anchor chunk, where ordinary flat maths is valid.
// docs/technical/world-coordinates.md section 4 is the design.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <optional>

namespace world {

	class Frame {
	  public:
		explicit Frame(ChunkCoordinate anchor);
		static Frame at(WorldPoint subject); // of a native point
		// For a structure in home form: anchored on the corner its own sheet's numbering puts at the subject, past the line
		// too, where no chunk of that sheet lies.
		static Frame atHome(WorldPoint subject);

		// A point of the sheet over a join line is taken across by itself, here and in every read below.
		bool reaches(WorldPoint point) const;

		glm::vec2		  meters(WorldPoint point) const;
		glm::dvec2		  metersExact(WorldPoint point) const;
		geometry::Vec2i64 millimeters(WorldPoint point) const; // frame millimetres, nearest, ties up

		// On the frame's sheet, in home form when it lies past the line (WorldGrid::native makes it storable). A frame at
		// native ground of the main sheet stops them at the line until it opens (section 13, step 19t).
		WorldPoint point(glm::vec2 meters) const;
		WorldPoint point(glm::dvec2 meters) const;
		WorldPoint point(geometry::Vec2i64 frameMillimeters) const;

		geometry::Ring millimeters(const PointRing& ring) const;
		PointRing	   ring(const geometry::Ring& frameMillimeters) const;

		bool operator==(const Frame&) const = default;

	  private:
		Frame(WorldPoint corner, std::int64_t pastEdgeNanometers);

		// None for a point its sheet's numbers don't reach.
		std::optional<WorldPoint::Nanometers> fromAnchor(WorldPoint point) const;
		WorldPoint::Nanometers				  reached(WorldPoint point) const;

		WorldPoint	 anchor;
		std::int64_t reachNanometers = 0;
		std::int64_t pastEdgeNanometers = 0; // how far past its sheet's edge a point it hands back may lie
	};

	// A point built from the millimetre point `vertex` (section 4, "Rounding is the same in every frame"): the vertex
	// plus `offsetMillimeters` rounded to the nearest millimetre, ties up. The offset is taken to the nanometre first,
	// as a world point would hold it, so an offset worked out in one frame's metres and one in another's, apart only by
	// those metres' rounding (well under a nanometre within a frame's reach), meet a tie the same way.
	geometry::Vec2i64 rounded(const geometry::Vec2i64& vertex, geometry::Vec2d offsetMillimeters);

	// Of a millimetre point pair, the second less the first, as double millimetres: exact.
	geometry::Vec2d differenceMillimeters(const geometry::Vec2i64& from, const geometry::Vec2i64& to);

} // namespace world
