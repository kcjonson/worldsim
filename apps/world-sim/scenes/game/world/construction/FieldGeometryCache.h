#pragma once

// What the ground pass draws of each field: its fill, its outline, and the lines of its rows, in metres of the field's
// own frame. Followed by FieldStore::version(), and of the fields only one whose outline or rows changed is worked out
// again.

#include "RowDirection.h"

#include <cedar/graphics/Rect.h>
#include <cedar/math/Types.h>
#include <fields/FieldStore.h>
#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace world_sim {

	/// A field whose rows the player is turning by its handle, shown at `rowMillidegrees` before they are set.
	struct FieldRowTurn {
		fields::FieldId field = fields::kInvalidField;
		std::int32_t	rowMillidegrees = 0;

		bool operator==(const FieldRowTurn&) const = default;
	};

	struct FieldGeom {
		fields::FieldId			 id = fields::kInvalidField;
		world::Frame			 frame;
		geometry::Ring			 ring; // what the rest is made from
		std::int32_t			 rowMillidegrees = 0;
		std::vector<cedar::Vec2> outline;
		std::vector<cedar::Vec2> fillVertices;
		std::vector<uint16_t>	 fillIndices;
		std::vector<RowLine>	 rowLines;
		cedar::Rect				 aabb;
	};

	class FieldGeometryCache {
	  public:
		void refresh(const fields::FieldStore& store, const std::optional<FieldRowTurn>& turning);

		/// In id order.
		[[nodiscard]] const std::vector<FieldGeom>& all() const { return drawn; }

		/// How many times a field's outline and its row lines have been worked out, for tests.
		[[nodiscard]] std::uint64_t outlineBuilds() const { return outlinesBuilt; }
		[[nodiscard]] std::uint64_t rowBuilds() const { return rowsBuilt; }

	  private:
		std::vector<FieldGeom>		 drawn;
		std::uint64_t				 builtVersion = 0; // a store starts there, with no field in it
		std::optional<FieldRowTurn>	 builtTurning;
		std::uint64_t				 outlinesBuilt = 0;
		std::uint64_t				 rowsBuilt = 0;
	};

} // namespace world_sim
