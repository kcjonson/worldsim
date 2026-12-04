#pragma once

#include "Polygon.h"

#include <cstdint>
#include <span>

// Reshaping a closed outline by an open chain drawn on it: the chain starts on the outline, runs
// wholly outside it or wholly inside it, and ends on the outline again. Either stretch of outline
// between the two ends can be replaced by the chain, which gives two candidate outlines, each the
// chain plus one stretch. Chain outside, the larger candidate is the outline grown by the region
// between the chain and the outline, and the smaller is that region. Chain inside, the chain
// divides the outline in two, and the larger part is kept. Exact integer geometry, no booleans.

namespace geometry {

	// An end of the chain counts as on the outline within this distance, which covers a point on a
	// slanted edge rounded to the millimetre grid (at most half a millimetre off in each axis).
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
		TouchesOutline,		// a point or segment between the ends meets the outline, or the chain has fewer than two points
	};

	struct ChainSplice {
		ChainSpliceStatus status = ChainSpliceStatus::TouchesOutline;
		ChainSide		  side = ChainSide::Outside;
		// Set only when status is Ok, all counter-clockwise. `ring` is the outline with both ends
		// inserted as vertices (an end within the tolerance of a corner takes the corner instead), so
		// `outline` and `piece` share their stretch with it exactly. Outside: `outline` is the grown
		// outline and `piece` the region added. Inside: `outline` is the part kept and `piece` the part
		// cut off; on an exact tie the kept part is the one holding the outline's corner with the least
		// y, then the least x.
		Ring ring;
		Ring outline;
		Ring piece;

		[[nodiscard]] bool ok() const { return status == ChainSpliceStatus::Ok; }
	};

	// Whether `point` lies on `ring`'s boundary within kChainAttachToleranceMm.
	[[nodiscard]] bool pointOnOutline(const Ring& ring, const Vec2i64& point);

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

} // namespace geometry
