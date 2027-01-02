#pragma once

// The axes worked ground is kept and cut in: whole millimetres along a field's rows and across them, from its first
// corner. A band's lines and the place work stops at are then whole numbers, so ground on the two sides of one shares
// its edge exactly.

#include <core/Vec2i64.h>
#include <polygon/Region.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <optional>

namespace fields {

	struct Field;

	struct RowAxes {
		world::Frame	  frame;
		geometry::Vec2i64 origin;			   // in `frame`
		std::int32_t	  rowMillidegrees = 0; // where x runs, from `frame`'s east toward its south; y is a quarter turn on

		bool operator==(const RowAxes&) const = default;
	};

	[[nodiscard]] RowAxes axesOf(const Field& field);

	/// Whether ground kept in one frame can lie on ground kept in the other, each within a structure's reach of its origin.
	[[nodiscard]] bool canMeet(const world::Frame& frame, const world::Frame& other);

	/// `places`, all within reach of its frame, to the nearest millimetre.
	[[nodiscard]] geometry::Ring	inRows(const RowAxes& rows, const world::PointRing& places);
	[[nodiscard]] world::WorldPoint placeOf(const RowAxes& rows, const geometry::Vec2i64& point);

	/// `ground` in other axes: the same numbers where the axes are one, and rounded once where the frames are. Between
	/// frames it goes by way of places, good to a millimetre or two; nullopt where `to` does not reach all of it.
	[[nodiscard]] std::optional<geometry::RegionPolygon>
	movedToRows(const RowAxes& from, const RowAxes& to, const geometry::RegionRings& ground);

} // namespace fields
