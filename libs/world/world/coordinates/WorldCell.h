#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace world {

	class CellSize {
	  public:
		static constexpr std::optional<CellSize> fromMillimeters(std::int64_t millimeters) {
			return millimeters > 0 ? std::optional(CellSize(static_cast<double>(millimeters) * 1e-3)) : std::nullopt;
		}

		constexpr double meters() const { return sizeMeters; }

	  private:
		explicit constexpr CellSize(double meters)
			: sizeMeters(meters) {}

		double sizeMeters;
	};

	// A cube of space that a place falls in: a name to file things under. The cubes are cut from real metres, the unit
	// direction times the planet's radius. What one covers is WorldGrid's to say (cellCenter, metersToCell).
	class WorldCell {
	  public:
		static constexpr int kAxisBits = 40;

		WorldCell() = default;

		// A name no place's cell has, to file something that isn't a place under among cells.
		static WorldCell placeless(std::uint64_t number) {
			WorldCell cell;
			cell.low = number;
			cell.high = kPlaceless;
			return cell;
		}
		// The number it was made with, absent for a place's cell.
		std::optional<std::uint64_t> placelessNumber() const { return high == kPlaceless ? std::optional(low) : std::nullopt; }

		bool				 operator==(const WorldCell&) const = default;
		std::strong_ordering operator<=>(const WorldCell&) const = default;

		// A number for random draws, the same for the cell every time. It is no name for the cell: another may have it.
		std::uint64_t drawNumber() const {
			std::uint64_t mixed = low * 0x9e3779b97f4a7c15ULL;
			mixed ^= high + 0x632be59bd9b4e019ULL + (mixed << 6) + (mixed >> 2);
			mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ULL;
			mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebULL;
			return mixed ^ (mixed >> 31);
		}

		// A cell as text, which no other of its size has: a name to put in an id.
		std::string text() const { return std::to_string(high) + "," + std::to_string(low); }

	  private:
		friend class WorldGrid;

		static constexpr std::uint64_t kPlaceless = std::uint64_t{1} << 63;
		static constexpr std::uint64_t kAxisMask = (std::uint64_t{1} << kAxisBits) - 1;

		// Forty bits an axis, and the eight left over for what isn't a place. A colonist's memory holds thousands of these.
		explicit WorldCell(const std::array<std::int64_t, 3>& axes) {
			const std::uint64_t middle = static_cast<std::uint64_t>(axes[1]) & kAxisMask;
			low = (static_cast<std::uint64_t>(axes[0]) & kAxisMask) | middle << kAxisBits;
			high = middle >> (64 - kAxisBits) | (static_cast<std::uint64_t>(axes[2]) & kAxisMask) << (2 * kAxisBits - 64);
		}
		std::array<std::int64_t, 3> axes() const {
			const auto wide = [](std::uint64_t bits) {
				return static_cast<std::int64_t>(bits << (64 - kAxisBits)) >> (64 - kAxisBits);
			};
			return {wide(low), wide(low >> kAxisBits | high << (64 - kAxisBits)), wide(high >> (2 * kAxisBits - 64))};
		}

		std::uint64_t low = 0;
		std::uint64_t high = 0;
	};
	static_assert(sizeof(WorldCell) == 16);

	inline std::string cellText(WorldCell cell) {
		return cell.text();
	}

} // namespace world

template <>
struct std::hash<world::WorldCell> {
	std::size_t operator()(const world::WorldCell& cell) const noexcept { return static_cast<std::size_t>(cell.drawNumber()); }
};
