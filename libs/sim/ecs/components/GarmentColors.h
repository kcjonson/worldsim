#pragma once

// GarmentColors Component
//
// The colours of one garment, on its UniqueItem's entity, so they go wherever it goes. Set when the garment is made and
// never after. A garment without one has its definition's.
//
// Related docs:
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include <cedar/graphics/Color.h>

#include <vector>

namespace ecs {

	struct GarmentColors {
		std::vector<cedar::Color> colors; ///< every colour of the garment def, in its order
	};

} // namespace ecs
