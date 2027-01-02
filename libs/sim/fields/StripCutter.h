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

	/// How wide and long the strips of each work are.
	struct StripSizes {
		StripSize till;
		StripSize sow;

		StripSizes(const StripSize& tilling, const StripSize& sowing)
			: till(tilling),
			  sow(sowing) {}
		// Not explicit: where the crop doesn't matter one size does for both.
		StripSizes(const StripSize& both) // NOLINT(google-explicit-constructor)
			: StripSizes(both, both) {}

		[[nodiscard]] const StripSize& of(StripWork work) const { return work == StripWork::Sow ? sow : till; }
	};

	/// A strip and what is closed of it, a bit for each half metre from its start.
	struct ClosedStrip {
		StripKey	  key;
		std::uint64_t halfMetres = 0;
	};

	/// The half metres of a field's strips for `work` that `outline`, in its rows, lies over, which closes the whole width of each; one it
	/// only borders isn't closed. A single point closes the one it is on. Strips outside the field may be among them.
	[[nodiscard]] std::vector<ClosedStrip> closedBy(
		ecs::EntityID		  field,
		std::int32_t		  rowMillidegrees,
		const StripSize&	  size,
		const geometry::Ring& outline,
		StripWork			  work = StripWork::Till
	);

	/// Reads the field and the worked ground as they are when it is made, so it goes when either changes.
	class StripCutter {
	  public:
		StripCutter(const Field& field, const WorkedGround& worked, const StripSizes& sizes);
		/// For the strip of `stretch` alone, in the field as it was when work began: it may be gone now, or its rows turned.
		StripCutter(const Stretch& stretch, const WorkedGround& worked);

		/// The bands and segments the field may reach into. Some strips among them have no ground.
		[[nodiscard]] IndexRange bands(StripWork work = StripWork::Till) const;
		[[nodiscard]] IndexRange segments(std::int32_t band, StripWork work = StripWork::Till) const;

		/// Every strip for `work` among those that `box` lies over, in key order. One it only borders isn't.
		[[nodiscard]] std::vector<StripKey> keysTouching(const geometry::TreeBox& box, StripWork work = StripWork::Till) const;

		/// The strip's ground that is in the field and to be worked, neither Tilled nor Sown for tilling and Tilled for sowing, less its
		/// closed half metres, a bit for each from its start: none when it is done, or when the key is not of the field as it lies
		/// now. The same for a strip whatever others were cut.
		[[nodiscard]] std::vector<geometry::RegionPolygon> open(const StripKey& key, std::uint64_t closed = 0) const;

		/// The strip's ground that is in the field and Tilled, or Sown with whatever, as `state` says: not for Worked, which is open.
		[[nodiscard]] std::vector<geometry::RegionPolygon> groundOf(const StripKey& key, GroundState state) const;

		/// The part of `piece`, one of open(key), worked by going along the row from `from`, one of its ends, to `to`. It is
		/// cut on the field's own edge as open() is, so what is open afterwards begins at the stop. A stop within
		/// kLeastWorkedMm of an end or a corner moves to it, and work over less than that gives nothing, nor does work along a tip while
		/// it is under a millimetre wide. Ground past the stop that is too small to be left comes with it. Ground that came open beside
		/// the piece after it was cut is no part of it, and stays open.
		[[nodiscard]] std::vector<geometry::RegionPolygon>
		openBetween(const StripKey& key, const geometry::RegionPolygon& piece, std::int64_t from, std::int64_t to) const;

		/// Whether the ground there, in the field's rows, has had that work: Tilled or Sown, or for sowing Sown alone. None on the edge
		/// of it has.
		[[nodiscard]] bool isWorkedAt(const geometry::Vec2i64& point, StripWork work = StripWork::Till) const;

		/// Whether any Tilled ground comes near the strip: with none there is nothing to sow in it, which costs less to see than a cut.
		[[nodiscard]] bool mayHaveTilled(const StripKey& key) const;

		/// The field's outline in its rows, with the corners about that strip and not all the others.
		[[nodiscard]] geometry::Ring outlineAbout(const StripKey& key) const;

	  private:
		StripCutter(ecs::EntityID field, const RowAxes& rows, geometry::Ring outlineInRows, const StripSizes& sizes);

		/// Keeps the rings that meet `about`.
		void keepWorked(const WorkedGround& ground, const geometry::TreeBox& about);

		struct BoxedRing {
			geometry::Ring	  ring;
			geometry::TreeBox box;
		};

		/// What of the field is to have that work between two corners.
		[[nodiscard]] std::vector<geometry::RegionPolygon>
		openIn(StripWork work, const geometry::Vec2i64& low, const geometry::Vec2i64& high) const;
		/// What of the field is in `rings` between two corners.
		[[nodiscard]] std::vector<geometry::RegionPolygon>
		groundIn(const std::vector<BoxedRing>& rings, const geometry::Vec2i64& low, const geometry::Vec2i64& high) const;

		ecs::EntityID		   field;
		RowAxes				   rows;
		StripSizes			   sizes;
		std::vector<BoxedRing> outline;
		std::vector<BoxedRing> tilled;
		std::vector<BoxedRing> sown;
	};

} // namespace fields
