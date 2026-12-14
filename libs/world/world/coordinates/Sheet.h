#pragma once

#include <cstdint>

// The three sheets the ground is laid on (docs/technical/world-coordinates.md section 2).
// Only the main sheet exists until the caps are built.

namespace world {

	enum class Sheet : std::uint8_t { Main, North, South };

} // namespace world
