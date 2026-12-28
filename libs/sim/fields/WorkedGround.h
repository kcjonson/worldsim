#pragma once

// The ground colonists have worked (docs/technical/ground-state-and-strips.md): exact shapes, which stay when a field is
// removed or its rows are turned. It knows nothing of fields.

#include "RowAxes.h"

#include <core/BoxTree.h>
#include <polygon/Region.h>

#include <cstdint>
#include <vector>

namespace fields {

	/// The least length of work along a row, and the least width ground is worked at.
	inline constexpr std::int64_t kLeastWorkedMm = 20;

	/// Whether ground counts as done as it is: narrower than kLeastWorkedMm on average, or under a hundredth of a square
	/// metre. The rounding between two pieces of work leaves such ground, and nobody is sent to it.
	[[nodiscard]] bool tooSmallToWork(const geometry::RegionRings& ground);

	[[nodiscard]] geometry::TreeBox boxOf(const geometry::Ring& ring);

	/// Ground worked in one field's axes. Its polygons share no ground by more than rounding, with each other or with
	/// another patch's.
	struct GroundPatch {
		RowAxes								 rows;
		std::vector<geometry::RegionPolygon> ground;
	};

	class WorkedGround {
	  public:
		/// In the order they were begun.
		[[nodiscard]] const std::vector<GroundPatch>& patches() const { return records; }

		/// Adds `ground`, in `rows`, to the patch with those axes, or begins one. Fills the holes too small to work.
		void join(const RowAxes& rows, const std::vector<geometry::RegionPolygon>& ground);

	  private:
		std::vector<GroundPatch> records;
	};

} // namespace fields
