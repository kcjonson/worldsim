#pragma once

// Where two foundations meet, rooms and walking go by the walls around a space, whichever foundation they stand on
// (building-construction: Shared edges). A seam closure is what joins two walls on either side of the seam: derived
// from the foundations and walls as they stand, never stored, so every build and demolish order gives the same
// answer. Rooms take its link, nav and the item rules take its fill, and the wall and opening rules are judged by it.
// Exact integer decisions; only the fill's corners and a link's foot on a centre line are rounded to the millimetre.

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
	};

	// Which walls stand: the built ones (rooms, nav, walking), or every wall with a blueprint counted as built (the
	// wall and opening rules, so a wall drawn now is judged against the walls planned beside it).
	enum class SeamWalls : std::uint8_t { Built, Every };

	struct SeamClosure {
		SeamClosureShape shape = SeamClosureShape::EndToEnd;
		// The wall whose free end closes the seam; back to back, the one with the lower id.
		SegmentId wall = kInvalidSegment;
		SegmentId partner = kInvalidSegment;
		// The free end of `wall` that closes it, and for end to end the partner's end it meets. kInvalidVertex where
		// there is none.
		VertexId end = kInvalidVertex;
		VertexId partnerEnd = kInvalidVertex;
		// Where a room's outline crosses the seam: from the free end to the partner's end, or to the foot on the
		// partner's centre line. Back to back has none.
		geometry::Vec2i64 linkFrom{};
		geometry::Vec2i64 linkTo{};
		// The ground the closure makes solid, overlapping both walls' bands: convex and counter-clockwise.
		geometry::Ring fill;

		[[nodiscard]] bool hasLink() const { return shape != SeamClosureShape::BackToBack; }
	};

	// Whether two foundations meet at a seam: they touch (a corner of one within kFoundationTouchToleranceMm of the
	// other's outline) and neither is the other's pending extension, which counts as part of its target.
	[[nodiscard]] bool areSeamPartners(const Foundation& first, const Foundation& second);

	// Every closure across every seam of `world`, among the walls `walls` takes (and `takenAsBuilt` whatever its
	// state). A free end facing the seam takes the nearest partner it can close against; a pair of flush walls back to
	// back closes the slot between them. Sorted by shape, then wall, partner, and end.
	[[nodiscard]] std::vector<SeamClosure>
	seamClosures(const ConstructionWorld& world, SeamWalls walls, SegmentId takenAsBuilt = kInvalidSegment);

	// The stretch of `wall`'s centre line, in millimetres from its v0, that `closure`'s fill lies beside: the fill's
	// projection onto it, clipped to the wall. A closure end to end is the wall's when it closes on a corner the wall
	// meets at. nullopt when the closure is not one of that wall's, or misses it.
	[[nodiscard]] std::optional<std::pair<double, double>>
	seamClosureStretch(const ConstructionWorld& world, const SeamClosure& closure, SegmentId wall);

	// Pairs of walls on two foundations that meet whose bands come closer than `clearanceMm` with nothing closing
	// the gap between them: neither the two walls themselves nor two walls joined to them where they reach the seam
	// close it. Among the walls `walls` takes, lower id first in each pair, sorted.
	[[nodiscard]] std::vector<std::pair<SegmentId, SegmentId>> unclosedSeamPairs(
		const ConstructionWorld& world, const std::vector<SeamClosure>& closures, SeamWalls walls, std::int64_t clearanceMm
	);

	// Strict minimum distance between two wall bands (geometry::band rings, or a bare centre line of two points) is
	// below `thresholdMm`, probing every corner of each against the other's edges both ways: exact for two
	// convex rings that do not overlap.
	[[nodiscard]] bool bandsCloserThan(const geometry::Ring& first, const geometry::Ring& second, std::int64_t thresholdMm);

} // namespace construction
