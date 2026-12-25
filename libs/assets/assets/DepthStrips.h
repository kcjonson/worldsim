#pragma once

// Depth strips (docs/technical/rendering/rotatable-placed-items.md, sections 6.7 and 8; walls-with-height.md,
// section 8.1): a plan shape cut into vertical bands of the screen, a strip for each interval of the shape in each
// band, so each strip sorts in the upright stream by the southern edge of its own interval. A placed item and a wall
// graph are cut by the one cutter. Pure functions, safe on any thread.

#include "assets/ViewConfig.h"

#include <glm/vec2.hpp>

#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace assets {

	/// A collider edge as it crosses a band, never vertical there.
	struct StripEdge {
		glm::vec2 from{0.0F};
		glm::vec2 to{0.0F};

		[[nodiscard]] float yAt(float x) const { return from.y + (to.y - from.y) * (x - from.x) / (to.x - from.x); }
	};

	/// A band's interval that holds no strip.
	inline constexpr uint32_t kNoStrip = std::numeric_limits<uint32_t>::max();

	/// One interval of the collider within a band: the trapezoid between a northern edge and the next southern one.
	struct StripInterval {
		StripEdge north;
		StripEdge south;
		float	  anchor = 0.0F; ///< the southern edge's largest y in the band
		float	  rise = 0.0F;	 ///< how far the southern edge rises across the band
		uint32_t  strip = kNoStrip; ///< the strip it is in, into StripCut::strips
	};

	/// A vertical band of the screen with no collider vertex inside it, and the collider's intervals in it, north to
	/// south.
	struct StripBand {
		float					   minX = 0.0F;
		float					   maxX = 0.0F;
		std::vector<StripInterval> intervals;
	};

	/// Something standing on the collider whose drawing is cut into the strips: one convex piece of plan shape (a placed
	/// part's footprint), in metres from the pivot.
	struct StripOccupant {
		std::vector<glm::vec2> ring;
		float				   liftMeters = 0.0F; ///< how far it reaches up the screen
		uint32_t			   id = 0;
	};

	/// An occupant's triangles between two screen x values, which go to one strip.
	struct StripOccupantPiece {
		uint32_t occupant = 0; ///< its id
		float	 minX = 0.0F;  ///< -infinity at the first band
		float	 maxX = 0.0F;  ///< +infinity at the last band
	};

	/// One depth strip: an interval of the collider within one band, or a merged run of them.
	struct DepthStrip {
		/// The largest plan y of its interval's southern edge within its bands (the largest of a merged run).
		float anchorLocalY = 0.0F;
		/// The largest plan y of its interval's northern edge within its bands: what stands south of it and north of the
		/// anchor, in the strip's x range, stands beside the solid and not behind or in front of it.
		float backLocalY = 0.0F;
		/// Its box relative to the pivot. In x, its bands, the cut's first and last widened by the outline's half width,
		/// and out to an occupant's outline where that reaches into a band beside it that holds no collider. In y, with
		/// occupants the screen range that holds their triangles in it at every level; without, the plan range of its
		/// intervals.
		float minX = 0.0F;
		float maxX = 0.0F;
		float minY = 0.0F;
		float maxY = 0.0F;
		/// The x range of its bands: -infinity and +infinity at the cut's first and last band.
		float bandMinX = 0.0F;
		float bandMaxX = 0.0F;
		/// Each occupant's triangles in it, by x range, ordered by occupant then x.
		std::vector<StripOccupantPiece> pieces;
	};

	/// A collider cut into depth strips: its bands left to right, and its strips in ascending anchorLocalY, ties left
	/// to right. A collider or an occupant with a coordinate that is not finite has no cut: no bands and no strips.
	struct StripCut {
		std::vector<StripBand>	bands;
		std::vector<DepthStrip> strips;
	};

	/// Cuts a collider whose every interval is occupied (a wall graph's footprint): a strip for each interval of each
	/// band, merged left to right. The rings are the collider's boundary loops, concave or not, the collider on the same
	/// side of each: a hole winds against the loop around it. No two intervals of a band are joined across a gap,
	/// however narrow: two walls that near are a far one and a near one, not one thing. A side that leans is cut no
	/// finer than each 2 mm it leans by, however far its southern edge rises there.
	[[nodiscard]] StripCut cutDepthStrips(std::span<const std::vector<glm::vec2>> colliderRings, const ViewConfig& config);

	/// Cuts a collider that convex occupants stand on (a placed item's parts): an interval holds a strip when an
	/// occupant has a piece in it, and the strip records those pieces and the box that holds them raised by their lifts.
	/// Each collider ring is a solid of its own, wound either way. `outlineReachMeters` is how far an occupant's
	/// outline reaches past its ring (ViewConfig::outlineReachMeters).
	[[nodiscard]] StripCut cutDepthStrips(
		std::span<const std::vector<glm::vec2>> colliderRings, std::span<const StripOccupant> occupants, float outlineReachMeters,
		const ViewConfig& config
	);

} // namespace assets
