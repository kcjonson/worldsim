#pragma once

#include <ecs/EntityID.h>

#include <cstdint>

namespace fields {

	/// A strip of a field, by where it lies in the field's rows and not by the ground in it, so cutting again never changes
	/// it. Turning the rows makes every key another.
	struct StripKey {
		ecs::EntityID field = ecs::kInvalidEntity;
		std::int32_t  rowMillidegrees = 0;
		std::int32_t  band = 0;	   // counted across the rows from the field's first corner
		std::int32_t  segment = 0; // counted along them
	};

} // namespace fields
