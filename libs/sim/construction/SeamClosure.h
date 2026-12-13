#pragma once

// Where two foundations meet, rooms and walking go by the walls around a space, whichever foundation they stand on
// (building-construction: Host Foundation). A seam closure is what joins two walls on either side of the seam: derived
// from the foundations and walls as they stand, never stored, so every build and demolish order gives the same
// answer. Rooms take its links, nav and the item rules take its fill, and the wall and opening rules are judged by it.
// Exact integer decisions; only the fill's corners and a link's ends on a centre line are rounded to the millimetre.

#include "ConstructionWorld.h"

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace construction {

	// How far a wall end or a flush wall may lie off where it sits exactly and still close a seam: the inset corners
	// at each end of a closure rounded to the millimetre (up to 0.71 mm each), a band corner rounded again (0.71 mm),
	// and a snapped corner on a slanted edge up to a millimetre off the neighbour's line. Pinned by the rotation sweep
	// in SeamClosure.test.cpp.
	inline constexpr std::int64_t kSeamSlackMm = 4;

	enum class SeamClosureShape : std::uint8_t {
		EndToEnd,	   // two wall ends facing each other across the seam
		EndToWallSide, // a wall end against the side of the neighbour's flush wall
		BackToBack,	   // two flush walls along the seam, one each side
		CornerToCorner, // two wall junctions at a corner where the two foundations touch at a point
	};

	// Which walls stand: the built ones (rooms, nav, walking), or every wall with a blueprint counted as built (the
	// wall and opening rules, so a wall is judged against the walls planned beside it).
	enum class SeamWalls : std::uint8_t { Built, Every };

	// Where a room's outline crosses the seam: from a point on one wall's centre line to a point on another's, each
	// a vertex of its wall or a place the outline splits it.
	struct SeamLink {
		geometry::Vec2i64 from{};
		geometry::Vec2i64 to{};
		SegmentId		  fromWall = kInvalidSegment;
		SegmentId		  toWall = kInvalidSegment;
	};

	struct SeamClosure {
		SeamClosureShape shape = SeamClosureShape::EndToEnd;
		// The wall whose free end closes the seam; back to back, the one with the lower id; corner to corner, the
		// lowest id at `end`.
		SegmentId wall = kInvalidSegment;
		// The wall it closes against; corner to corner, the lowest id at `partnerEnd`.
		SegmentId partner = kInvalidSegment;
		// The free end of `wall` that closes it, and for end to end the partner's end it meets; corner to corner, the
		// two junctions. kInvalidVertex where there is none.
		VertexId end = kInvalidVertex;
		VertexId partnerEnd = kInvalidVertex;
		// End to end and end to wall side: the one link from the free end. Back to back: the two caps across the slot
		// at the ends of the stretch the walls share, so the slot opens onto no room. Corner to corner: the one link
		// from junction to junction.
		std::vector<SeamLink> links;
		// The ground the closure makes solid, overlapping both walls' bands: convex and counter-clockwise.
		geometry::Ring fill;
	};

	// Whether two foundations meet at a seam: they touch (a corner of one within kFoundationTouchToleranceMm of the
	// other's outline) and neither is the other's pending extension, which counts as part of its target.
	[[nodiscard]] bool areSeamPartners(const Foundation& first, const Foundation& second);

	// Every closure across every seam of `world`, among the walls `walls` takes (and `takenAsBuilt` whatever its
	// state). A free end facing the seam takes the nearest partner it can close against; a pair of flush walls back to
	// back closes the slot between them; two junctions at the corner where two foundations touch at a point close the
	// pinch between them. Sorted by shape, then wall, partner, and end.
	[[nodiscard]] std::vector<SeamClosure>
	seamClosures(const ConstructionWorld& world, SeamWalls walls, SegmentId takenAsBuilt = kInvalidSegment);

	// The closures, and the pairs of walls on two foundations that meet whose bands come closer than `clearanceMm`
	// with nothing closing the gap between them. A pair is closed when the two walls connect through shared vertices,
	// closures, and the corners where the two foundations touch (a wall ending at its inset corner there waits for
	// the walls that will meet it), using only walls whose bands come within `clearanceMm` of both, so a gap is
	// never taken as closed the long way round a room. Lower id first in each pair, sorted.
	struct SeamState {
		std::vector<SeamClosure>					 closures;
		std::vector<std::pair<SegmentId, SegmentId>> unclosed;
	};
	[[nodiscard]] SeamState seamState(const ConstructionWorld& world, SeamWalls walls, std::int64_t clearanceMm);

	// The stretch of `wall`'s centre line, in millimetres from its v0, that `closure`'s fill lies beside: the fill's
	// projection onto it, clipped to the wall. A closure end to end is the wall's when it closes on a corner the wall
	// meets at, and one corner to corner is every wall's at either junction. nullopt when the closure is not one of
	// that wall's, or misses it.
	[[nodiscard]] std::optional<std::pair<double, double>>
	seamClosureStretch(const ConstructionWorld& world, const SeamClosure& closure, SegmentId wall);

	// Strict minimum distance between two wall bands (geometry::band rings, or a bare centre line of two points) is
	// below `thresholdMm`, probing every corner of each against the other's edges both ways: exact for two
	// convex rings that do not overlap.
	[[nodiscard]] bool bandsCloserThan(const geometry::Ring& first, const geometry::Ring& second, std::int64_t thresholdMm);

} // namespace construction
