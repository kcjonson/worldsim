#pragma once

// The hash a checksum of the simulation's state is made of (SimulationChecksum.h).

#include <random/SplitMix64.h>
#include <world/coordinates/WorldCell.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <bit>
#include <concepts>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>
#include <vector>

namespace ecs {

	/// Hashes values in the order they are added.
	class StateHash {
	  public:
		StateHash() = default;
		/// Of one of many things whose hashes are summed: `id` keeps two alike apart.
		explicit StateHash(uint64_t id) { add(id); }

		[[nodiscard]] uint64_t value() const { return state; }

		template <typename Value>
			requires std::integral<Value> || std::is_enum_v<Value>
		void add(Value value) {
			state = foundation::splitMix64(state ^ static_cast<uint64_t>(value));
		}
		// The bits, so the smallest drift shows.
		void add(float value) { add(std::bit_cast<uint32_t>(value)); }
		void add(double value) { add(std::bit_cast<uint64_t>(value)); }
		void add(std::string_view text) {
			add(text.size());
			for (const char letter : text) {
				add(letter);
			}
		}
		void add(glm::vec2 value) { addAll(value.x, value.y); }
		void add(const glm::dvec3& value) { addAll(value.x, value.y, value.z); }
		void add(const world::WorldCell& cell) { add(cell.drawNumber()); }
		void add(const world::WorldPoint& point) {
			add(point.isSomewhere());
			if (point.isSomewhere()) {
				const geometry::globe::Place place = point.place();
				addAll(place.x, place.y, place.z);
			}
		}
		template <typename Value>
		void add(const std::optional<Value>& value) {
			add(value.has_value());
			if (value.has_value()) {
				add(*value);
			}
		}
		template <typename Value>
		void add(const std::vector<Value>& values) {
			add(values.size());
			for (const Value& value : values) {
				add(value);
			}
		}

		template <typename... Values>
		void addAll(const Values&... values) {
			(add(values), ...);
		}

	  private:
		uint64_t state = 0;
	};

} // namespace ecs
