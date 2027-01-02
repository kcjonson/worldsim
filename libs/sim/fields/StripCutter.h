#pragma once

// The strips a field is worked by (docs/technical/ground-state-and-strips.md, Strips). All of it is in the field's row
// axes (RowAxes.h).

#include "FieldConfig.h"
#include "RowAxes.h"
#include "StripKey.h"

#include <core/BoxTree.h>
#include <core/Vec2i64.h>
#include <polygon/Region.h>

#include <cstdint>
#include <vector>

namespace fields {

	struct Field;
	struct Stretch;
	class WorkedGround;
	enum class GroundState : std::uint8_t;

	/// From `first` up to `end`, which isn't one.
	struct IndexRange {
		std::int32_t first = 0;
		std::int32_t end = 0;
	};

	/// A strip and what is closed of it, a bit for each half metre from its start.
	struct ClosedStrip {
		StripKey	  key;
		std::uint64_t halfMetres = 0;
	};

	/// The half metres of a field's strips that `outline`, in its rows, lies over, which closes the whole width of each; one it
	/// only borders isn't closed. A single point closes the one it is on. Strips outside the field may be among them.
	[[nodiscard]] std::vector<ClosedStrip>
	closedBy(ecs::EntityID field, std::int32_t rowMillidegrees, const StripSize& size, const geometry::Ring& outline);

	/// Reads the field and the worked ground as they are when it is made, so it goes when either changes.
	class StripCutter {
	  public:
		StripCutter(const Field& field, const WorkedGround& worked, const StripSize& size);
		/// For the strip of `stretch` alone, in the field as it was when work began: it may be gone now, or its rows turned.
		StripCutter(const Stretch& stretch, const WorkedGround& worked, const StripSize& size);

		/// The bands and segments the field may reach into. Some strips among them have no ground.
		[[nodiscard]] IndexRange bands() const;
		[[nodiscard]] IndexRange segments(std::int32_t band) const;

		/// Every strip among those that `box` lies over, in key order. One it only borders isn't.
		[[nodiscard]] std::vector<StripKey> keysTouching(const geometry::TreeBox& box) const;

		/// The strip's ground that is in the field and neither Tilled nor Sown, less its closed half metres, a bit for each from its
		/// start: none when it is done, or when the key is not of the field as it lies now. The same for a strip whatever
		/// others were cut.
		[[nodiscard]] std::vector<geometry::RegionPolygon> open(const StripKey& key, std::uint64_t closed = 0) const;

		/// The strip's ground that is in the field and Tilled, or Sown with whatever, as `state` says: not for Worked, which is open.
		[[nodiscard]] std::vector<geometry::RegionPolygon> groundOf(const StripKey& key, GroundState state) const;

		/// The part of `piece`, one of open(key), worked by going along the row from `from`, one of its ends, to `to`. It is
		/// cut on the field's own edge as open() is, so what is open afterwards begins at the stop. A stop within
		/// kLeastWorkedMm of an end or a corner moves to it, and work over less than that gives nothing, nor does work along a tip while
		/// it is under a millimetre wide. Ground past the stop that is too small to be left comes with it.
		[[nodiscard]] std::vector<geometry::RegionPolygon>
		openBetween(const StripKey& key, const geometry::RegionPolygon& piece, std::int64_t from, std::int64_t to) const;

		/// Whether the ground there, in the field's rows, is Tilled or Sown. None on the edge of it is.
		[[nodiscard]] bool isWorkedAt(const geometry::Vec2i64& point) const;

		/// The field's outline in its rows, with the corners about that strip and not all the others.
		[[nodiscard]] geometry::Ring outlineAbout(const StripKey& key) const;

	  private:
		StripCutter(ecs::EntityID field, const RowAxes& rows, geometry::Ring outlineInRows, const StripSize& size);

		/// Keeps the rings that meet `about`.
		void keepWorked(const WorkedGround& ground, const geometry::TreeBox& about);

		struct BoxedRing {
			geometry::Ring	  ring;
			geometry::TreeBox box;
		};

		[[nodiscard]] std::vector<geometry::RegionPolygon> openIn(const geometry::Vec2i64& low, const geometry::Vec2i64& high) const;

		ecs::EntityID		   field;
		RowAxes				   rows;
		StripSize			   size;
		std::vector<BoxedRing> outline;
		std::vector<BoxedRing> tilled;
		std::vector<BoxedRing> sown;
	};

} // namespace fields
