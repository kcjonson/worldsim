#pragma once

#include <ecs/EntityID.h>

#include <cassert>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>

namespace fields {

	/// What a strip is worked for. Each has strips of its own, of other ground and maybe another width.
	enum class StripWork : std::uint8_t {
		Till,
		Sow,
		Reap,
	};

	/// A strip of a field, by where it lies in the field's rows and not by the ground in it, so cutting again never changes
	/// it. Turning the rows makes every key another, but for one to reap, which lies in the rows its plants were sown in.
	struct StripKey {
		ecs::EntityID field = ecs::kInvalidEntity;
		std::int32_t  rowMillidegrees = 0;
		std::int32_t  band = 0;	   // counted across the rows from the field's first corner
		std::int16_t  segment = 0; // counted along them; small, as a claim is no larger for a strip (ClaimTarget)
		StripWork	  work = StripWork::Till;
		std::uint32_t patch = 0; // to reap alone: which of WorkedGround::patches() is reaped in it, and so which planting

		bool				 operator==(const StripKey&) const = default;
		std::strong_ordering operator<=>(const StripKey&) const = default;
	};

	/// A segment counted in a wider type. Fields lie within a few kilometres of their frames, thousands short of the last one.
	constexpr std::int16_t segmentNumber(std::int64_t segment) {
		assert(std::in_range<std::int16_t>(segment));
		return static_cast<std::int16_t>(segment);
	}

} // namespace fields

template <>
struct std::hash<fields::StripKey> {
	std::size_t operator()(const fields::StripKey& key) const noexcept {
		std::uint64_t mixed = 0;
		for (const std::uint64_t part :
			 {key.field,
			  std::uint64_t{key.patch},
			  std::uint64_t{static_cast<std::uint32_t>(key.rowMillidegrees)} << 8U | static_cast<std::uint64_t>(key.work),
			  std::uint64_t{static_cast<std::uint32_t>(key.band)} << 32U | static_cast<std::uint32_t>(key.segment)}) {
			mixed = (mixed ^ part) * 0x9E3779B97F4A7C15ULL;
			mixed ^= mixed >> 32U;
		}
		return static_cast<std::size_t>(mixed);
	}
};
