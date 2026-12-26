#pragma once

#include "Polygon.h"
#include "Region.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// Reshaping a closed outline by an open chain drawn on it: the chain starts on the outline, runs
// wholly outside it or wholly inside it, and ends on the outline again. Either stretch of outline
// between the two ends can be replaced by the chain, which gives two candidate outlines, each the
// chain plus one stretch. Chain outside, the larger candidate is the outline grown by the region
// between the chain and the outline, and the smaller is that region. Chain inside, the chain
// divides the outline in two, and the larger part is kept. Exact integer geometry, no booleans.
//
// On a region with holes a chain starts and ends on one of its rings. From a hole's edge, a chain in the open ground
// divides it and adds the smaller part, and one in the region cuts from it. A cut may run into the other rings, over
// open ground or along an edge: only region is taken off, found by a boolean when it does.

namespace geometry {

	// An end of the chain counts as on the outline within this distance, which covers a point on a
	// slanted edge rounded to the millimetre grid (at most half a millimetre off in each axis). Found
	// with attachPoint, in doubles, the millimetre survives the float metres the tools hold it in.
	constexpr std::int64_t kChainAttachToleranceMm = 1;

	enum class ChainSide {
		Outside,
		Inside,
	};

	enum class ChainSpliceStatus {
		Ok,
		StartOffOutline,	// the chain's first point is not on the outline
		EndOffOutline,		// the chain's last point is not on the outline
		AttachesAtOnePoint, // both ends land on the same point of the outline
		TouchesOutline,		// a point or segment between the ends touches the outline, or the chain has fewer than two points
		CrossesOutline,		// a segment between the ends crosses the outline to its other side
		WrapsAround,		// outside, the chain goes round the whole outline: none of its corners would be left
		LiesOnOutline,		// every point and segment of the chain lies on the outline: it adds or cuts nothing
		EndsOnAnotherRing,	// the chain starts on one ring of a region and ends on another
		LeavesTwoParts,		// the cut would leave a region in more than one piece
		TakesTwoParts,		// the cut would take off more than one piece
	};

	struct ChainSplice {
		ChainSpliceStatus status = ChainSpliceStatus::TouchesOutline;
		ChainSide		  side = ChainSide::Outside;
		// Set only when status is Ok, all counter-clockwise. `ring` is the outline with both ends
		// inserted as vertices (an end within the tolerance of a corner takes the corner instead), so
		// `piece` shares its stretch with it exactly. Outside: `outline` is the grown outline and `piece`
		// the region added. Inside: `outline` is the part kept and `piece` the part cut off; on an exact
		// tie the kept part is the one holding the corner, other than the chain's ends, with the least y,
		// then the least x. `outline` drops corners left on a straight line (a chain point on one).
		Ring ring;
		Ring outline;
		Ring piece;

		[[nodiscard]] bool ok() const { return status == ChainSpliceStatus::Ok; }
	};

	// Whether `point` lies on `ring`'s boundary within kChainAttachToleranceMm.
	[[nodiscard]] bool pointOnOutline(const Ring& ring, const Vec2i64& point);

	// Where a point meant as an end of a chain lands on `ring` (`pointMm` in millimetres, off the
	// lattice allowed): when it is within `edgeCatchMm` of the ring, its foot rounded to the millimetre,
	// or the ring's corner nearest that rounded foot when one is closer than `cornerCatchMm`. Computed in
	// doubles, so the result is within kChainAttachToleranceMm of the ring at any distance from the
	// origin. Nothing when the point is farther than `edgeCatchMm` from the ring.
	[[nodiscard]] std::optional<Vec2i64> attachPoint(const Ring& ring, const Vec2d& pointMm, double cornerCatchMm, double edgeCatchMm);

	// `ring` with each of `points` that lies on the inside of one of its edges (within
	// kChainAttachToleranceMm, and not at a corner) inserted there. A merge runs the union on it, so a
	// stretch two rings share is shared corner for corner.
	[[nodiscard]] Ring withPointsOnOutline(const Ring& ring, std::span<const Vec2i64> points);

	// An open chain being drawn: its first point on `ring`, and no later point or segment meeting the
	// ring anywhere but at that first point. `side` is meaningful when status is Ok and the chain has
	// a second point. A chain of one point on the ring is Ok.
	struct ChainProgress {
		ChainSpliceStatus status = ChainSpliceStatus::TouchesOutline;
		ChainSide		  side = ChainSide::Outside;

		[[nodiscard]] bool ok() const { return status == ChainSpliceStatus::Ok; }
	};
	[[nodiscard]] ChainProgress followChain(const Ring& ring, std::span<const Vec2i64> chain);

	// Splice the finished `chain` (both ends on `ring`, at least two points) into `ring`, a simple
	// ring of either winding. The candidates are not checked for anything beyond how the chain
	// attaches: a chain that crosses itself gives outlines that do too.
	[[nodiscard]] ChainSplice spliceChain(const Ring& ring, std::span<const Vec2i64> chain);

	// The ring of `region` that `point` lies on within kChainAttachToleranceMm.
	[[nodiscard]] std::optional<std::size_t> ringHolding(const RegionRings& region, const Vec2i64& point);

	// attachPoint on the ring of `region` it lands nearest `pointMm` on.
	struct RegionAttach {
		std::size_t ringIndex = 0;
		Vec2i64		point;
	};
	[[nodiscard]] std::optional<RegionAttach>
	attachPoint(const RegionRings& region, const Vec2d& pointMm, double cornerCatchMm, double edgeCatchMm);

	// followChain from whichever ring the chain starts on. `side` is of the region: Outside in a hole too. A chain inside
	// may meet the other rings, but not pass outside the outer one.
	[[nodiscard]] ChainProgress followChain(const RegionRings& region, std::span<const Vec2i64> chain);

	// The region with the finished `chain` spliced into the ring it starts and ends on, set only when status is Ok.
	// Outside: `outline` is the region with `piece` added. Inside: `outline` is the region less `piece`, a cut from the
	// outer ring keeping the part with more area.
	struct RegionSplice {
		ChainSpliceStatus status = ChainSpliceStatus::TouchesOutline;
		ChainSide		  side = ChainSide::Outside;
		RegionPolygon	  outline;
		RegionPolygon	  piece;

		[[nodiscard]] bool ok() const { return status == ChainSpliceStatus::Ok; }
	};
	[[nodiscard]] RegionSplice spliceChain(const RegionRings& region, std::span<const Vec2i64> chain);

} // namespace geometry
