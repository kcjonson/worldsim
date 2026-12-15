#pragma once

#include <world/coordinates/WorldPoint.h>

#include <array>
#include <cassert>
#include <cstddef>
#include <glm/vec2.hpp>
#include <optional>

namespace ecs {

	/// The spots a mover may stand on to work one target, nearest the mover first
	/// (NavigationSystem::standPointsBeside).
	template <typename Point> struct BasicStandPoints {
		static constexpr std::size_t kCapacity = 2;
		std::array<Point, kCapacity> points{};
		std::size_t					 count = 0;

		void push(Point point) {
			assert(count < kCapacity);
			points[count++] = point;
		}
		[[nodiscard]] bool		  empty() const { return count == 0; }
		[[nodiscard]] std::size_t size() const { return count; }
		[[nodiscard]] Point		  operator[](std::size_t index) const {
			  assert(index < count);
			  return points[index];
		}
		[[nodiscard]] std::optional<Point> nearest() const { return count > 0 ? std::optional<Point>(points[0]) : std::nullopt; }
	};

	// In play-frame metres, until world coordinates step 16 deletes them.
	using StandPoints = BasicStandPoints<glm::vec2>;
	using WorldStandPoints = BasicStandPoints<world::WorldPoint>;

} // namespace ecs
