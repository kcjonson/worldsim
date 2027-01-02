#pragma once

#include "../core/Vec2i64.h"
#include "../polygon/Region.h"

#include <cstdint>
#include <vector>

// Polygon booleans over an arrangement of the input edges (Arrangement + HalfEdge): insert every edge, find which
// faces the fills cover, and walk the covered faces' outline into rings, CCW round the outside and CW round a hole.
//
// `unionRegions` merges two foundation outlines (selection, floors that touch, and an extension into its
// foundation) into one outline with whatever holes it closes round. What has no one outline is rejected with a
// reason and never repaired. The shared-edge case (snapped-adjacent foundations) is the normal case, not the
// exception, so it is handled exactly via the arrangement's coincident-edge dedup rather than as a special path.

namespace geometry {

	enum class BooleanStatus {
		Ok,
		InvalidInput, // a ring is not simple, or has fewer than 3 vertices
		Disjoint,	  // no shared area or edge: not a single connected result
		PinchVertex,  // the result touches itself at a point: the inputs meet only there, or two of its rings do
	};

	struct BooleanResult {
		BooleanStatus status = BooleanStatus::InvalidInput;

		// Populated only when status == Ok, every ring of it simple.
		RegionPolygon region;

		bool ok() const { return status == BooleanStatus::Ok; }
	};

	// Union of two regions, each a simple ring with simple holes, as one region: success when they overlap in area or
	// share a length of edge. Simplified (1 mm) and re-validated before return.
	BooleanResult unionRegions(const RegionRings& a, const RegionRings& b);

	// Interior-intersection predicate: do the open interiors of a and b
	// overlap? Sharing only an edge or a vertex is NOT an interior overlap (that
	// is the legal snapped-adjacent foundation case), so this returns false there;
	// it returns true only when the rings share ground wider than the 1.5 mm that the rounding of corners to whole
	// millimetres can make two turned shapes share that only touch. Shared ground 3 mm wide always counts; between the two
	// it depends on how the strip is turned. Used to reject two
	// separate foundations placed on top of each other while allowing edge-to-edge
	// snapping. A region in the other's hole does not overlap it. Returns false on invalid (non-simple) input.
	bool ringsInteriorOverlap(const RegionRings& a, const RegionRings& b);

	// Whether a boolean's result rings are simplified, or keep the input's own vertices so the outline matches one built
	// from the same edges elsewhere (a river channel either side of a chunk border).
	enum class OutlineDetail : std::uint8_t { Simplified, Exact };

	// The union of several fills, each a group of rings filled by the nonzero rule (a point is in a group
	// when the group's rings wind round it a nonzero number of times, so a ring wound against the others
	// cuts a hole), as disjoint simple polygons with their holes. Where the region touches itself at a
	// single point the outline is split there, one ring each side, so every ring is simple on its own.
	// Rings may overlap, touch, cross themselves, or nest; zero-length edges are ignored. The result is
	// in the input's units, each ring simplified by kBooleanSimplifyEpsMm of them, or with Exact left as the arrangement
	// gives it (every input vertex and crossing on the outline kept); empty for no area.
	std::vector<RegionPolygon> unionOfFills(const std::vector<std::vector<Ring>>& groups,
											OutlineDetail detail = OutlineDetail::Simplified);

	// The same groups with every edge run through the whole-millimetre cells its crossings with the others round to,
	// and through any other corner's cell it passes (snap rounding), so that the edges meet at vertices alone. The
	// arrangement rounds a crossing and then looks for the crossings that made, and edges a millimetre apart over
	// metres can keep it at that for thousands of passes; from these it has none to round. No edge moves farther than
	// a cell.
	std::vector<std::vector<Ring>> snapRounded(std::vector<std::vector<Ring>> groups);

	// How a group of rings fills: where they wind round a point a nonzero number of times, or a positive one (so a
	// part of a ring turned inside out, wound clockwise, is left out).
	enum class FillRule : std::uint8_t { NonZero, Positive };

	// The region every group of `within` fills and no group of `without` fills, each group filled by `rule`, as
	// unionOfFills gives it. Empty when `within` is.
	std::vector<RegionPolygon> regionOfFills(const std::vector<std::vector<Ring>>& within, const std::vector<std::vector<Ring>>& without,
											 FillRule rule = FillRule::NonZero, OutlineDetail detail = OutlineDetail::Simplified);

	constexpr std::int64_t kBooleanSimplifyEpsMm = 1;

} // namespace geometry
