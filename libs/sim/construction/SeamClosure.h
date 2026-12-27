#pragma once

// Where two foundations meet, rooms and walking go by the walls around a space, whichever foundation they stand on
// (building-construction: Host Foundation). Built floors of one material that share a stretch of outline are one floor
// (ConstructionWorld::mergeTouching), so a seam is between two materials, at a corner where two floors touch, or beside
// a floor that is not built yet or has a change pending. A seam closure is what joins two walls on either side of it: derived
// from the foundations and walls as they stand, never stored, so every build and demolish order gives the same
// answer. Rooms take its links, nav and the item rules take its fill, and the wall and opening rules are judged by it.
// Exact integer decisions; only the fill's corners and a link's ends on a centre line are rounded to the millimetre.

#include "ConstructionWorld.h"

#include <core/Vec2i64.h>
#include <world/coordinates/Frame.h>
#include <polygon/Polygon.h>

#include <cstdint>
#include <map>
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
		EndToEnd,		// two wall ends facing each other across the seam
		EndToWallSide,	// a wall end against the side of the neighbour's flush wall
		BackToBack,		// two flush walls along the seam, one each side
		CornerToCorner, // two wall ends flush with the line the foundations share, slantwise across it from one another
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
		// two ends at the corner, free or junctions. kInvalidVertex where there is none.
		VertexId end = kInvalidVertex;
		VertexId partnerEnd = kInvalidVertex;
		// End to end and end to wall side: the one link from the free end. Back to back: the two caps across the slot
		// at the ends of the stretch the walls share, so the slot opens onto no room. Corner to corner: the one link
		// from end to end.
		std::vector<SeamLink> links;
		// The ground the closure makes solid, overlapping both walls' bands: convex and counter-clockwise.
		geometry::Ring fill;
	};

	// Whether two foundations meet at a seam: they touch (a corner of one within kFoundationTouchToleranceMm of the
	// other's outline, both read in `frame`) and neither is the other's pending extension, which counts as part of its
	// target. Two the frame does not both reach do not meet.
	[[nodiscard]] bool areSeamPartners(const world::Frame& frame, const ConstructionWorld& world, const Foundation& first, const Foundation& second);

	// The foundations that meet at seams, from one pass over the foundations' bounding boxes, and how near a seam a
	// wall stands for a closure or an unclosed pair to read it: its band's box within `reachMm` of both foundations of
	// a meeting pair. A wall no closure or pair reads changes neither, so the work on a world is bounded by the walls
	// near its seams, and a world with no foundations meeting does none past the boxes. Everything it holds and answers
	// is in `structure`'s frame's millimetres, and holds `structure`'s pieces only.
	class SeamNeighbourhood {
	  public:
		SeamNeighbourhood(const ConstructionWorld& world, const StructureGroup& structure, std::int64_t reachMm);

		[[nodiscard]] const world::Frame&	 frame() const { return structure_.frame; }
		[[nodiscard]] const StructureGroup& structure() const { return structure_; }
		// The outline of `foundation` in the frame; empty for one left out.
		[[nodiscard]] const geometry::RegionPolygon& outline(FoundationId foundation) const;

		[[nodiscard]] bool empty() const { return pairs.empty(); }
		// The foundations meeting `foundation` at a seam; empty when none does.
		[[nodiscard]] const std::vector<FoundationId>&						   partnersOf(FoundationId foundation) const;
		[[nodiscard]] const std::map<FoundationId, std::vector<FoundationId>>& allPartners() const { return partners; }
		// Whether a band with this bounding box stands near enough a seam to be read.
		[[nodiscard]] bool reaches(const geometry::Vec2i64& low, const geometry::Vec2i64& high) const;

	  private:
		struct MeetingPair {
			geometry::Vec2i64 firstLow;
			geometry::Vec2i64 firstHigh;
			geometry::Vec2i64 secondLow;
			geometry::Vec2i64 secondHigh;
		};
		StructureGroup									  structure_;
		std::int64_t									  reach = 0;
		std::map<FoundationId, geometry::RegionPolygon>	  outlines;
		std::vector<MeetingPair>						  pairs;
		std::map<FoundationId, std::vector<FoundationId>> partners;
	};

	// Every closure across every seam of `world`, among the walls `walls` takes (and `takenAsBuilt` whatever its
	// state). A free end facing the seam takes the nearest partner it can close against; a pair of flush walls back to
	// back closes the slot between them; two wall ends flush at the corner where two foundations touch at a point close
	// the pinch between them. Sorted by shape, then wall, partner, and end. Among `structure`'s pieces, links and fills
	// in its frame's millimetres.
	[[nodiscard]] std::vector<SeamClosure> seamClosures(
		const ConstructionWorld& world, const StructureGroup& structure, SeamWalls walls, SegmentId takenAsBuilt = kInvalidSegment
	);

	// The built walls' closures, worked out once for several walls each taken as built in turn (the sides builders
	// stand on, one wall goal after another): the same as seamClosures(world, SeamWalls::Built, segment) for each.
	class BuiltSeamClosures {
	  public:
		BuiltSeamClosures(const ConstructionWorld& world, const StructureGroup& structure);

		// The closures with `segment` taken as built: the shared ones when it is built already or stands nowhere a
		// closure reads, else worked out into `scratch`.
		[[nodiscard]] const std::vector<SeamClosure>& takingAsBuilt(SegmentId segment, std::vector<SeamClosure>& scratch) const;
		// The frame the closures are in, and the structure they are of.
		[[nodiscard]] const world::Frame&	 frame() const { return neighbourhood.frame(); }
		[[nodiscard]] const StructureGroup& structure() const { return neighbourhood.structure(); }

	  private:
		const ConstructionWorld* world;
		SeamNeighbourhood		 neighbourhood;
		std::vector<SeamClosure> closures;
	};

	// The closures, and the pairs of walls on two foundations that meet whose bands come closer than `clearanceMm`
	// with nothing closing the gap between them. A pair is closed when the two walls connect through shared vertices
	// and closures, walking only along walls whose bands come within `clearanceMm` of both. Lower id first in each
	// pair, sorted.
	struct SeamState {
		std::vector<SeamClosure>					 closures;
		std::vector<std::pair<SegmentId, SegmentId>> unclosed;
	};
	[[nodiscard]] SeamState seamState(const ConstructionWorld& world, const StructureGroup& structure, SeamWalls walls, std::int64_t clearanceMm);

	// The corner of `outline` that a wall end at `end`, of a wall `halfThicknessMm` thick either side, stands flush at.
	[[nodiscard]] std::optional<geometry::Vec2i64>
	cornerFlushAt(const geometry::RegionRings& outline, const geometry::Vec2i64& end, std::int64_t halfThicknessMm);

	// The stretch of `wall`'s centre line, in millimetres from its v0, that `closure`'s fill lies beside: the fill's
	// projection onto it, clipped to the wall. A closure end to end is the wall's when it closes on a corner the wall
	// meets at, and one corner to corner is every wall's at either of its ends. nullopt when the closure is not one of
	// that wall's, or misses it.
	[[nodiscard]] std::optional<std::pair<double, double>>
	seamClosureStretch(const ConstructionWorld& world, const world::Frame& frame, const SeamClosure& closure, SegmentId wall);

	// Strict minimum distance between two wall bands (geometry::band rings, or a bare centre line of two points), or the
	// outlines of two floors, is below `thresholdMm`, probing every corner of each against the other's edges both ways: exact for two
	// convex rings that do not overlap.
	[[nodiscard]] bool bandsCloserThan(const geometry::RegionRings& first, const geometry::RegionRings& second, std::int64_t thresholdMm);

} // namespace construction
