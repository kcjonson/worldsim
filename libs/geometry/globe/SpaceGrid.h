#pragma once

#include "../core/IntegerDivision.h"
#include "Place.h"

#include <glm/common.hpp>
#include <glm/ext/vector_int3_sized.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

// Finds what is near what on the round planet, by boxes in space.

namespace geometry::globe {

	// In whole millimetres from the planet's centre. Not a place's own numbers, which lie on a cube: these are where the
	// ground is.
	struct SpaceBox {
		glm::i64vec3 low;
		glm::i64vec3 high;

		bool meets(const SpaceBox& other) const {
			return low.x <= other.high.x && other.low.x <= high.x && low.y <= other.high.y && other.low.y <= high.y &&
				   low.z <= other.high.z && other.low.z <= high.z;
		}

		SpaceBox grown(std::int64_t millimeters) const { return {low - glm::i64vec3(millimeters), high + glm::i64vec3(millimeters)}; }

		SpaceBox with(const SpaceBox& other) const { return {glm::min(low, other.low), glm::max(high, other.high)}; }
	};

	inline SpaceBox boxAt(const Planet& planet, const glm::i64vec3& direction) {
		const glm::dvec3   spot = glm::normalize(glm::dvec3(direction)) * static_cast<double>(planet.radiusMillimeters());
		const glm::i64vec3 low(glm::floor(spot));
		return {low, low + glm::i64vec3(1)};
	}

	// Holds the places and all the ground between them: every line between two of them, and what lies inside an outline
	// they make. They all lie within a quarter of the way round of each other.
	inline SpaceBox boxRound(const Planet& planet, std::span<const Place> places) {
		assert(!places.empty());
		SpaceBox box = boxAt(planet, directionOf(places.front()));
		for (const Place& place : places.subspan(1)) {
			box = box.with(boxAt(planet, directionOf(place)));
		}
		// The ground between places no more than `across` apart rises less than across^2 / radius over them.
		const double across = glm::length(glm::dvec3(box.high - box.low));
		return box.grown(1 + static_cast<std::int64_t>(across * across / static_cast<double>(planet.radiusMillimeters())));
	}

	// Boxes by id: a grid for each doubling of size, an id in the one whose cells are at least as large as its box, in the
	// up to eight cells the box touches. nav/BoxGrid.h is the flat one; it holds two numbers a corner and knows
	// how to wrap, and neither is any use here.
	class SpaceGrid {
	  public:
		void insert(std::int32_t id, const SpaceBox& box) {
			const int level = levelFor(box);
			forEachCell(level, box, [&](const Cell& cell) { levels[static_cast<std::size_t>(level)][cell].push_back({id, box}); });
		}

		void erase(std::int32_t id, const SpaceBox& box) {
			const int level = levelFor(box);
			Cells&	  cells = levels[static_cast<std::size_t>(level)];
			forEachCell(level, box, [&](const Cell& cell) {
				const auto found = cells.find(cell);
				assert(found != cells.end());
				std::erase_if(found->second, [id](const Entry& entry) { return entry.id == id; });
				if (found->second.empty()) {
					cells.erase(found);
				}
			});
		}

		// Adds every id whose box meets this one to `out`, some more than once.
		void find(const SpaceBox& box, std::vector<std::int32_t>& out) const {
			const auto take = [&](const std::vector<Entry>& entries) {
				for (const Entry& entry : entries) {
					if (entry.box.meets(box)) {
						out.push_back(entry.id);
					}
				}
			};
			for (int level = 0; level < kLevels; ++level) {
				const Cells& cells = levels[static_cast<std::size_t>(level)];
				if (cells.empty()) {
					continue;
				}
				const glm::dvec3 across(cellOf(level, box.high) - cellOf(level, box.low) + glm::i64vec3(1));
				if (across.x * across.y * across.z > static_cast<double>(cells.size())) {
					for (const auto& [cell, entries] : cells) {
						take(entries);
					}
					continue;
				}
				forEachCell(level, box, [&](const Cell& cell) {
					if (const auto found = cells.find(cell); found != cells.end()) {
						take(found->second);
					}
				});
			}
		}

		// The ids whose boxes meet this one, ascending, each once.
		std::vector<std::int32_t> idsIn(const SpaceBox& box) const {
			std::vector<std::int32_t> ids;
			find(box, ids);
			std::ranges::sort(ids);
			ids.erase(std::ranges::unique(ids).begin(), ids.end());
			return ids;
		}

	  private:
		static constexpr int		  kLevels = 32;
		static constexpr std::int64_t kSmallestCell = 256;
		static_assert((kSmallestCell << (kLevels - 1)) > 4 * kLargestPlanetRadiusMillimeters);

		struct Cell {
			std::int64_t x;
			std::int64_t y;
			std::int64_t z;

			bool operator==(const Cell&) const = default;
		};

		struct CellHash {
			std::size_t operator()(const Cell& cell) const { return std::hash<Place>{}(Place{cell.x, cell.y, cell.z}); }
		};

		struct Entry {
			std::int32_t id;
			SpaceBox	 box;
		};

		using Cells = std::unordered_map<Cell, std::vector<Entry>, CellHash>;

		static int levelFor(const SpaceBox& box) {
			const glm::i64vec3 across = box.high - box.low;
			const std::int64_t side = std::max({across.x, across.y, across.z});
			int				   level = 0;
			while (level < kLevels - 1 && (kSmallestCell << level) < side) {
				++level;
			}
			return level;
		}

		static glm::i64vec3 cellOf(int level, const glm::i64vec3& corner) {
			const std::int64_t side = kSmallestCell << level;
			return {floorDiv(corner.x, side), floorDiv(corner.y, side), floorDiv(corner.z, side)};
		}

		template <typename Visit>
		static void forEachCell(int level, const SpaceBox& box, const Visit& visit) {
			const glm::i64vec3 low = cellOf(level, box.low);
			const glm::i64vec3 high = cellOf(level, box.high);
			for (std::int64_t z = low.z; z <= high.z; ++z) {
				for (std::int64_t y = low.y; y <= high.y; ++y) {
					for (std::int64_t x = low.x; x <= high.x; ++x) {
						visit(Cell{x, y, z});
					}
				}
			}
		}

		std::array<Cells, kLevels> levels;
	};

} // namespace geometry::globe
