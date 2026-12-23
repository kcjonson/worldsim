#pragma once

#include "../core/Vec2i64.h"
#include "../polygon/Polygon.h"

#include <cstdint>
#include <vector>

// Polygon booleans for foundation outlines (building-construction D2/G).
// Inputs are two SIMPLE rings; the only legal output is a SINGLE simple ring
// with no holes. Anything else is rejected with a reason and never repaired
// (D4 reject-don't-repair). Implemented as arrangement-insert + face
// classification on the planar-graph core (Arrangement + HalfEdge): insert both
// rings' edges, extract faces, classify each face's interior against the input
// rings, select the kept faces, then walk the half-edge boundary into result
// rings. A CW result ring means an enclosed hole; two CCW rings mean a split or
// disjoint pieces. Either is rejected for the foundation use case.
//
// `unionRings` merges two foundation outlines (selection, and an extension into
// its foundation). Both inputs are simple rings in integer millimeters, and the
// shared-edge case (snapped-adjacent foundations) is the normal case, not
// the exception, so it is handled exactly via the arrangement's coincident-edge
// dedup rather than as a special path.

namespace geometry {

	enum class BooleanStatus {
		Ok,
		InvalidInput,  // a ring is not simple, or has fewer than 3 vertices
		Disjoint,	   // no shared area or edge: not a single connected result
		PinchVertex,   // inputs meet only at a point: the result self-touches
		ResultHasHole, // a kept face encloses a void: an interior hole would form
	};

	struct BooleanResult {
		BooleanStatus status = BooleanStatus::InvalidInput;

		// The single simple CCW result ring. Populated only when status == Ok.
		Ring ring;

		bool ok() const { return status == BooleanStatus::Ok; }
	};

	// Union of two simple rings. Success only when the union is a
	// single simple hole-free ring (the inputs overlap in area or share a length
	// of edge). Failure modes: Disjoint (no shared area or edge), PinchVertex
	// (touch at a single point only), ResultHasHole (the union encloses a void),
	// InvalidInput. The result is simplified (1 mm) and re-validated before
	// return; identical rings return that ring, and b fully inside a returns a.
	BooleanResult unionRings(const Ring& a, const Ring& b);

	// Exact interior-intersection predicate: do the open interiors of a and b
	// overlap? Sharing only an edge or a vertex is NOT an interior overlap (that
	// is the legal snapped-adjacent foundation case), so this returns false there;
	// it returns true only when the rings share positive area. Used to reject two
	// separate foundations placed on top of each other while allowing edge-to-edge
	// snapping. Returns false on invalid (non-simple) input.
	bool ringsInteriorOverlap(const Ring& a, const Ring& b);

	// Whether a boolean's result rings are simplified, or keep the input's own vertices so the outline matches one built
	// from the same edges elsewhere (a river channel either side of a chunk border).
	enum class OutlineDetail : std::uint8_t { Simplified, Exact };

	// One piece of a region: a simple CCW outline and the simple CW outlines of its holes.
	struct RegionPolygon {
		Ring			  outer;
		std::vector<Ring> holes;
	};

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
	// a cell. For the few rings of one join, since it tries every pair of edges.
	std::vector<std::vector<Ring>> snapRounded(std::vector<std::vector<Ring>> groups);

	// How a group of rings fills: where they wind round a point a nonzero number of times, or a positive one (so a
	// part of a ring turned inside out, wound clockwise, is left out).
	enum class FillRule : std::uint8_t { NonZero, Positive };

	// The region every group of `within` fills and no group of `without` fills, each group filled by `rule`, as
	// unionOfFills gives it. Empty when `within` is.
	std::vector<RegionPolygon> regionOfFills(const std::vector<std::vector<Ring>>& within, const std::vector<std::vector<Ring>>& without,
											 FillRule rule = FillRule::NonZero);

	constexpr std::int64_t kBooleanSimplifyEpsMm = 1;

} // namespace geometry
