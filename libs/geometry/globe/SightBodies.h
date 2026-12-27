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
#include <span>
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

		// The opaque body this one is let into: a door's leaf and its wall, whose faces run on from one another. An edge of the
		// one that is an edge of the other the other way round is inside the two when both are opaque, so no look from outside them
		// meets it. Anywhere else they overlap,
		// and no corner of what is seen lies where they cross.
		std::optional<std::int32_t> letInto = std::nullopt;
	};

	class SightBodies {
	  public:
		explicit SightBodies(const Planet& planet);

		std::int32_t add(SightBody body);
		// For one that is in it, after those let into it unless it goes back in at once. Its id is used again.
		void remove(std::int32_t body);

		const SightBody& body(std::int32_t id) const { return bodies[static_cast<std::size_t>(id)]->drawn; }

		// The bodies with some of their outline within `radius` of the eye, ascending.
		std::vector<std::int32_t> within(const Frame& eye, std::int64_t radiusMillimeters) const;

		// What a look from the frame's origin has to be stopped by, for computeVisibilityPolygon: the edges of opaque bodies
		// within the radius. Those that face away are left out when what the eye sees is the same without them, to a
		// millimetre, and `backsHidden` says whether they were. `leftOut` are bodies taken as not there.
		struct Occluders {
			std::vector<OccluderSegment> edges;
			bool						 backsHidden = false;
			std::int64_t				 boxesCompared = 0;
		};
		Occluders facing(const Frame& eye, std::int64_t radiusMillimeters, std::span<const std::int32_t> leftOut = {}) const;

		// The same edges, in another order, by bodies already worked out in the eye's frame, each with its edges in the order it was added with: a look
		// has them all, and working them out again is a good part of its cost. `near` has every opaque body within the radius.
		struct Flat {
			std::int32_t					 body = 0;
			std::span<const OccluderSegment> edges;
		};
		Occluders facing(const Frame& eye, std::int64_t radiusMillimeters, std::span<const Flat> near) const;

		// Whether a place is inside an opaque body or on its edge.
		bool insideSolid(const Place& place, std::span<const std::int32_t> leftOut = {}) const;

		// Whether the frame's origin is on the solid side of an edge.
		static bool facesAway(const OccluderSegment& edge);

	  private:
		struct Body {
			SightBody				  drawn;
			std::vector<std::int32_t> edges; // by the drawn one's
		};

		static constexpr std::int32_t kNone = -1;

		struct Edge {
			Segment		 line;
			std::int32_t body = 0;
			// How many others it crosses or touches, but for one that runs on from its end, or one of a body let into its own or
			// that its own is let into. A back face there is what makes the crossing a corner of what is seen.
			std::int32_t contacts = 0;
			// The body let into its own, or that its own is let into, that has this edge the other way round.
			std::int32_t coveredBy = kNone;
		};

		// An edge in the eye's frame, or nothing for one too short to be there.
		static std::optional<OccluderSegment> inFrame(const Frame& frame, const Segment& line);

		bool isLetInto(std::int32_t body, std::int32_t other) const;
		Occluders withoutBacks(Occluders found, bool backsNeeded, const Frame& eye, std::span<const std::int32_t> leftOut) const;
		bool touch(std::int32_t first, std::int32_t second) const;
		// Marks the edges it shares with the body it is let into, or takes the marks off those.
		void cover(std::int32_t body, bool isIn);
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
