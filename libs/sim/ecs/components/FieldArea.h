#pragma once

// What makes an entity a field's. The field itself is a record of the store (fields/FieldStore.h).

#include <cstdint>

namespace ecs {

	struct FieldArea {
		std::uint64_t fieldId = 0;
	};

} // namespace ecs
