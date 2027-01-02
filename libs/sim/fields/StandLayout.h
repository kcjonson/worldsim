#pragma once

// Where the stands of a crop are, worked out from the ground it was sown on (docs/technical/crops.md, Why stands aren't
// stored). All of it is in the axes that ground is kept in (RowAxes.h). Slots as long as a stand is wide lie end to end
// along rows as far apart, counted from the origin of those axes, and a stand is there while the middle of its slot is in
// the ground. So a cut leaves every stand on either side of it as it was, but where a middle is within 2 mm of the cut: a
// cut made in other axes is rounded into these, and that decides which side such a stand is on.

#include "Plantings.h"
#include "StripCutter.h"

#include <core/Vec2i64.h>
#include <polygon/Region.h>

#include <cstdint>
#include <vector>

namespace assets {
	struct Cultivation;
}

namespace fields {

	struct Stand {
		std::int32_t	  row = 0;
		std::int32_t	  slot = 0;
		geometry::Vec2i64 at;			// its own place, a little off the middle of its slot
		float			  size = 1.0F;	// times the crop's own
		float			  ahead = 0.0F; // of its planting (standDegreeDays)
		std::uint16_t	  draw = 0;		// which variant it is: variantOf

		bool operator==(const Stand&) const = default;
	};

	/// Which of a stage's `variants`, 1 or more, a stand is. Stages may have different numbers of them.
	[[nodiscard]] std::uint32_t variantOf(const Stand& stand, std::uint32_t variants);

	/// A crop's stand width, and so the distance between its rows and the length of its slots.
	[[nodiscard]] std::int64_t standMillimeters(const assets::Cultivation& crop);

	/// Of the strips a crop is sown in: a whole number of its rows, as near the width tilled at once as that comes. With no stand
	/// to go by, the width tilled.
	[[nodiscard]] StripSize sowingSize(const StripSize& tilling, std::int64_t standMm);

	/// Some rows, and some of the slots along each.
	struct StandBlock {
		IndexRange rows;
		IndexRange slots;
	};

	/// All that could have a stand on `ground`.
	[[nodiscard]] StandBlock blockOver(const std::vector<geometry::RegionPolygon>& ground, std::int64_t standMm);

	/// The stands of `planting` in that block of `ground`, by row and then by slot. Blocks that share nothing and cover it all
	/// have each stand once between them, so a large patch can be done a block at a time.
	[[nodiscard]] std::vector<Stand>
	standsIn(const std::vector<geometry::RegionPolygon>& ground, PlantingId planting, std::int64_t standMm, const StandBlock& block);

} // namespace fields
