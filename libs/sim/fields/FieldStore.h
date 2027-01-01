#pragma once

// The fields there are (docs/technical/fields-architecture.md, The model). A field is no piece of a building: it blocks
// nothing, so nothing that reads the ConstructionWorld hears of one.
//
// The store keeps the rules that concern a field alone, so no caller can put a bad one in. What ground it lies on and
// what it would overlap are judgeGround's (FieldGround.h), and its entity is makeField's (FieldEntity.h).

#include "FieldConfig.h"

#include <ecs/EntityID.h>
#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <string>
#include <vector>

namespace fields {

	using FieldId = std::uint64_t;
	inline constexpr FieldId kInvalidField = 0;

	/// Rows have no front end, so half a turn is every direction there is.
	inline constexpr std::int32_t kHalfTurnMillidegrees = 180'000;
	inline constexpr double		  kMillidegreesPerDegree = 1000.0;

	struct Field {
		FieldId		id = kInvalidField;
		std::string name;
		/// The one it was drawn in, which the player's tool begins at the first corner placed.
		world::Frame   frame;
		geometry::Ring ring; // whole millimetres in `frame`, counter-clockwise by the flat tests
		/// The corners of `ring` as places. A place goes back to its millimetres only to within one, so what must have the
		/// outline exactly takes `frame` and `ring`.
		world::PointRing outline;
		std::int32_t	 rowMillidegrees = 0; // from `frame`'s east toward its south, 0 up to kHalfTurnMillidegrees
		std::uint32_t	 crop = 0;			  // the definition of the plant to grow in it; 0 until the player picks one
		ecs::EntityID	 entity = ecs::kInvalidEntity;
	};

	/// What a field is called until the player renames it: "Field 2".
	[[nodiscard]] std::string nameGiven(FieldId id);

	class FieldStore {
	  public:
		explicit FieldStore(const FieldConfig& config)
			: rules(config) {}

		[[nodiscard]] const std::vector<Field>& all() const { return records; } // in id order
		/// Null for an id not in the store. Good until the next write.
		[[nodiscard]] const Field* get(FieldId id) const;
		[[nodiscard]] FieldId	   nextId() const { return next; }
		/// Moves with every change, and only then.
		[[nodiscard]] std::uint64_t		 version() const { return changes; }
		/// Moves only when a field comes or goes, so what is worked out from the outlines outlives a new name or new rows.
		[[nodiscard]] std::uint64_t		 outlinesVersion() const { return outlineChanges; }
		[[nodiscard]] const FieldConfig& config() const { return rules; }

		/// Why no field has the outline `ring`, millimetres in one frame, in the player's words; empty when one may.
		[[nodiscard]] std::string shapeRefusal(const geometry::Ring& ring) const;

		// Each write answers why it was refused, and then has changed nothing, or an empty text.

		struct Added {
			FieldId		id = kInvalidField;
			std::string refusal;
		};
		/// Named by its number (nameGiven), which is given out once. `ring` may wind either way.
		Added					  add(const world::Frame& frame, geometry::Ring ring, std::int32_t rowMillidegrees);
		[[nodiscard]] std::string setRows(FieldId id, std::int32_t rowMillidegrees);
		[[nodiscard]] std::string rename(FieldId id, const std::string& name);
		/// `crop` is a definition with a <cultivation>, or 0 for none.
		[[nodiscard]] std::string setCrop(FieldId id, std::uint32_t crop);
		[[nodiscard]] std::string remove(FieldId id);
		/// The entity that stands for the field; makeField's to call.
		void setEntity(FieldId id, ecs::EntityID entity);

	  private:
		Field* find(FieldId id);

		FieldConfig		   rules;
		std::vector<Field> records;
		FieldId			   next = 1;
		std::uint64_t	   changes = 0;
		std::uint64_t	   outlineChanges = 0;
	};

} // namespace fields
