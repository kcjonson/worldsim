#pragma once

// A field in the world: its record, and the entity that stands for it, which its marks and goals belong to and which
// holds the chunks under it. The record is the truth. The player's tool, the dev verbs, and a replay all make and remove
// fields here.

#include "FieldStore.h"

#include <cstdint>
#include <string>

namespace construction {
	class DrawnAreas;
}

namespace ecs {
	class World;
}

namespace fields {

	/// Make a field of `ring`, millimetres in `frame`, unless its shape or its ground is refused; then nothing is made.
	/// `areas` reads `store`.
	FieldStore::Added makeField(
		ecs::World&						world,
		FieldStore&						store,
		const construction::DrawnAreas& areas,
		const world::Frame&				frame,
		const geometry::Ring&			ring,
		std::int32_t					rowMillidegrees
	);

	/// Between updates: its marks, the work on them, and the entity go at once. Answers why it can't, or an empty text.
	[[nodiscard]] std::string removeField(ecs::World& world, FieldStore& store, FieldId id);

} // namespace fields
