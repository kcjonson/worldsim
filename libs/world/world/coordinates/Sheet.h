#pragma once

#include <cstdint>

// The three sheets the ground is laid on (docs/technical/world-coordinates.md section 2).
// The caps' numbers work; nothing stands on one until the line opens (section 13, step 19t).

namespace world {

	enum class Sheet : std::uint8_t { Main, North, South };

} // namespace world
