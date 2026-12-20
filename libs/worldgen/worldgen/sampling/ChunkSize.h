#pragma once

// The one source of the chunk's size: every sheet's chunks are this many metres square, one tile a metre
// (docs/technical/world-coordinates.md rule 11). Every other chunk-size constant derives from it.

#include <cstdint>

namespace worldgen {

	inline constexpr std::int32_t kChunkMeters = 512;

} // namespace worldgen
