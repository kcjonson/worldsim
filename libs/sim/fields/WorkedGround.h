#pragma once

// The ground colonists have worked (docs/technical/ground-state-and-strips.md): exact shapes, which stay when a field is
// removed or its rows are turned. It knows nothing of fields.

#include "RowAxes.h"

#include <core/BoxTree.h>
#include <polygon/Region.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace fields {

	/// The least length of work along a row, and the least width ground is worked at.
	inline constexpr std::int64_t kLeastWorkedMm = 20;

	/// Whether ground counts as done as it is: narrower than kLeastWorkedMm on average, or under a hundredth of a square
	/// metre. The rounding between two pieces of work leaves such ground, and nobody is sent to it.
	[[nodiscard]] bool tooSmallToWork(const geometry::RegionRings& ground);

	/// Drops the corners rounding left on slanted edges, which are within a millimetre of the edge without them. The ends of an
	/// edge along the rows or across them stay: the work beside it is cut on the same line, and an end moved off that line
	/// would leave a slit as long as the edge. What has no width left goes.
	void simplifyWorked(std::vector<geometry::RegionPolygon>& ground);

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

		struct Joined {
			std::size_t		  patch = 0; // among patches()
			geometry::TreeBox box;		 // in its rows
		};
		/// Moves with every join.
		[[nodiscard]] std::uint64_t			  revision() const { return joins.size(); }
		[[nodiscard]] std::span<const Joined> joinedSince(std::uint64_t earlier) const {
			return std::span(joins).subspan(static_cast<std::size_t>(earlier));
		}

	  private:
		std::vector<GroundPatch> records;
		std::vector<Joined>		 joins; // one for each piece joined
	};

} // namespace fields
