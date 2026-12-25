#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace world::globe {

	struct ChunkName {
		std::int32_t band = 0;	 // north from the equator
		std::int32_t number = 0; // east from longitude 0

		// One number no other chunk has: what its random draws are keyed by.
		constexpr std::uint64_t key() const {
			return std::uint64_t{static_cast<std::uint32_t>(band)} << 32U | static_cast<std::uint32_t>(number);
		}

		auto operator<=>(const ChunkName&) const = default;
	};

} // namespace world::globe

template <>
struct std::hash<world::globe::ChunkName> {
	std::size_t operator()(const world::globe::ChunkName& name) const noexcept {
		const std::uint64_t mixed = name.key() * 0x9E3779B97F4A7C15U;
		return static_cast<std::size_t>(mixed ^ mixed >> 32U);
	}
};
