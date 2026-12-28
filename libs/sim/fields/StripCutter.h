#pragma once

// The strips a field is worked by (docs/technical/ground-state-and-strips.md, Strips). All of it is in the field's row
// axes (RowAxes.h).

#include "FieldConfig.h"
#include "RowAxes.h"
#include "StripKey.h"

#include <core/BoxTree.h>
#include <polygon/Region.h>

#include <cstdint>
#include <vector>

namespace fields {

	struct Field;
	class WorkedGround;

	/// From `first` up to `end`, which isn't one.
	struct IndexRange {
		std::int32_t first = 0;
		std::int32_t end = 0;
	};

	/// Reads the field and the worked ground as they are when it is made, so it is made for one cut and dropped.
	class StripCutter {
	  public:
		StripCutter(const Field& field, const WorkedGround& worked, const StripSize& size);

		/// The bands and segments the field may reach into. Some strips among them have no ground.
		[[nodiscard]] IndexRange bands() const;
		[[nodiscard]] IndexRange segments(std::int32_t band) const;

		/// The strip's ground that is in the field and not yet worked: none when it is done, or when the key is not of the
		/// field as it lies now. The same for a strip whatever others were cut.
		[[nodiscard]] std::vector<geometry::RegionPolygon> open(const StripKey& key) const;

	  private:
		struct BoxedRing {
			geometry::Ring	  ring;
			geometry::TreeBox box;
		};

		ecs::EntityID		   field;
		RowAxes				   rows;
		StripSize			   size;
		std::vector<BoxedRing> outline;
		std::vector<BoxedRing> worked;
	};

	/// The part of a strip's open ground worked by going along the row from `from` to `to`, either way. A stop within
	/// kLeastWorkedMm of an end or a corner moves to it, and work over less than that gives nothing.
	[[nodiscard]] std::vector<geometry::RegionPolygon>
	groundBetween(const std::vector<geometry::RegionPolygon>& open, std::int64_t from, std::int64_t to);

} // namespace fields
