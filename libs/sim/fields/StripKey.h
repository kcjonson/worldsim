#pragma once

#include <ecs/EntityID.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace fields {

	/// A strip of a field, by where it lies in the field's rows and not by the ground in it, so cutting again never changes
	/// it. Turning the rows makes every key another.
	struct StripKey {
		ecs::EntityID field = ecs::kInvalidEntity;
		std::int32_t  rowMillidegrees = 0;
		std::int32_t  band = 0;	   // counted across the rows from the field's first corner
		std::int32_t  segment = 0; // counted along them

		bool				 operator==(const StripKey&) const = default;
		std::strong_ordering operator<=>(const StripKey&) const = default;
	};

} // namespace fields

template <>
struct std::hash<fields::StripKey> {
	std::size_t operator()(const fields::StripKey& key) const noexcept {
		std::uint64_t mixed = 0;
		for (const std::uint64_t part :
			 {key.field,
			  std::uint64_t{static_cast<std::uint32_t>(key.rowMillidegrees)},
			  std::uint64_t{static_cast<std::uint32_t>(key.band)} << 32U | static_cast<std::uint32_t>(key.segment)}) {
			mixed = (mixed ^ part) * 0x9E3779B97F4A7C15ULL;
			mixed ^= mixed >> 32U;
		}
		return static_cast<std::size_t>(mixed);
	}
};
