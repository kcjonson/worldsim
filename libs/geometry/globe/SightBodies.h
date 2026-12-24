#pragma once

#include "../core/Vec2i64.h"
#include "../visibility/Visibility.h"
#include "Frame.h"
#include "Place.h"
#include "PlacePredicates.h"
#include "SpaceGrid.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// What can stand in the way of sight on the round planet: walls, the pieces that join structures, trunks, and furniture
// (docs/technical/world-coordinates.md section 6).
//
// A look is worked out by the flat code in visibility/, in whole millimetres in the frame at the eye. What is straight on the
// ground is straight there, and a corner two edges share stays shared, so what was closed on the ground is closed.

namespace geometry::globe {

	// One body: closed outlines with the solid on the left by the flat tests in a Frame, so counter-clockwise round the
	// outside and clockwise round a room.
	struct SightBody {
		std::vector<Segment> edges;

		// Whether it stops sight. Small bodies only thin it, and whoever adds one decides which it is, from the body's own
		// numbers: a frame's rounding could take one a millimetre under the limit on one spot and over it on another. A piece
		// from joinPieces is always opaque, however small.
		bool isOpaque = true;
	};

	class SightBodies {
	  public:
		explicit SightBodies(const Planet& planet);

		std::int32_t add(SightBody body);
		// For one that is in it. Its id is used again.
		void remove(std::int32_t body);

		const SightBody& body(std::int32_t id) const { return bodies[static_cast<std::size_t>(id)]->drawn; }

		// The bodies with some of their outline within `radius` of the eye, ascending.
		std::vector<std::int32_t> within(const Frame& eye, std::int64_t radiusMillimeters) const;

		// What a look from the frame's origin has to be stopped by, for computeVisibilityPolygon: the edges of opaque bodies
		// within the radius. Those that face away are left out when what the eye sees is the same without them, to a
		// millimetre, and `backsHidden` says whether they were.
		struct Occluders {
			std::vector<OccluderSegment> edges;
			bool						 backsHidden = false;
			std::int64_t				 boxesCompared = 0;
		};
		Occluders facing(const Frame& eye, std::int64_t radiusMillimeters) const;

		// Whether a place is inside an opaque body or on its edge.
		bool insideSolid(const Place& place) const;

		// Whether the frame's origin is on the solid side of an edge.
		static bool facesAway(const OccluderSegment& edge);

	  private:
		struct Body {
			SightBody				  drawn;
			std::vector<std::int32_t> edges; // by the drawn one's
		};

		struct Edge {
			Segment		 line;
			std::int32_t body = 0;
			// How many others it crosses or touches, but for one that runs on from its end. A back face there is what makes the
			// crossing a corner of what is seen.
			std::int32_t contacts = 0;
		};

		// An edge in the eye's frame, or nothing for one too short to be there.
		static std::optional<OccluderSegment> inFrame(const Frame& frame, const Segment& line);

		bool touch(std::int32_t first, std::int32_t second) const;
		void countContacts(std::int32_t edge, std::int32_t change);

		Planet planet;

		std::vector<std::optional<Body>> bodies;
		std::vector<std::int32_t>		 freeBodies;
		SpaceGrid						 opaqueGrid; // the opaque ones, by all the ground they lie round

		std::vector<Edge>		  edges;
		std::vector<std::int32_t> freeEdges;
		// A look reaches some 30 m each way, and most edges are a metre or two long.
		SpaceGrid edgeGrid{16'000};
	};

} // namespace geometry::globe
