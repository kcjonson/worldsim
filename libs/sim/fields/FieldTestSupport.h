#pragma once

#include "FieldConfig.h"

namespace fields::test {

	/// Limits a small field drawn in a test keeps to.
	inline constexpr FieldConfig kRules{.outline = {.maxPoints = 100, .leastPointDistanceMm = 500, .leastAreaSquareMeters = 4.0}};

} // namespace fields::test
