#pragma once

#include "../core/IncrementalHashMap.h"
#include "../core/IntegerDivision.h"
#include "../core/PagedVector.h"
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
#include <limits>
#include <span>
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
	//
	// Each box is kept once, and a cell lists only ids. Cells are told apart by a hash alone: two that share one share a
	// list, and a box from the wrong cell is turned away like any other that is too far off.
	class SpaceGrid {
	  public:
		SpaceGrid() = default;

		// With no cells smaller than `leastCell` millimetres, for small things that are always asked for from a wide box: one
		// that spans more cells than there are ids has to look at every id.
		explicit SpaceGrid(std::int64_t leastCell) {
			while (leastLevel < kLevels - 1 && (kSmallestCell << leastLevel) < leastCell) {
				++leastLevel;
			}
		}

		// For an id that isn't in it. Ids index an array, so they should be small.
		void insert(std::int32_t id, const SpaceBox& box) {
			while (boxes.size() <= static_cast<std::size_t>(id)) {
				boxes.push_back(kNowhere);
			}
			boxes[static_cast<std::size_t>(id)] = box;
			const int level = levelFor(box);
			++idsAt[static_cast<std::size_t>(level)];
			forEachCell(level, box, [&](std::uint32_t cell) {
				std::int32_t* first = cells.find(cell);
				const Entry	  entry{id, first == nullptr ? kNone : *first};
				std::int32_t  at = freeEntry;
				if (at == kNone) {
					at = static_cast<std::int32_t>(entries.size());
					entries.push_back(entry);
				} else {
					freeEntry = entries[static_cast<std::size_t>(at)].next;
					entries[static_cast<std::size_t>(at)] = entry;
				}
				if (first == nullptr) {
					cells.insert(cell, at);
				} else {
					*first = at;
				}
			});
		}

		// For an id that is in it.
		void erase(std::int32_t id) {
			SpaceBox& box = boxes[static_cast<std::size_t>(id)];
			const int level = levelFor(box);
			--idsAt[static_cast<std::size_t>(level)];
			forEachCell(level, box, [&](std::uint32_t cell) {
				std::int32_t* link = cells.find(cell);
				assert(link != nullptr);
				const bool alone = entries[static_cast<std::size_t>(*link)].next == kNone;
				while (entries[static_cast<std::size_t>(*link)].id != id) {
					link = &entries[static_cast<std::size_t>(*link)].next;
				}
				const std::int32_t gone = *link;
				Entry&			   entry = entries[static_cast<std::size_t>(gone)];
				*link = entry.next;
				entry.next = freeEntry;
				freeEntry = gone;
				if (alone) {
					cells.erase(cell);
				}
			});
			box = kNowhere;
		}

		// The box an id in it was put in with.
		const SpaceBox& boxOf(std::int32_t id) const { return boxes[static_cast<std::size_t>(id)]; }

		// Calls `visit(id)` for every id whose box meets this one, some more than once, until it returns true, and returns
		// whether it did. Adds how many boxes it looked at to `compared`.
		template <typename Visit>
		bool any(const SpaceBox& box, const Visit& visit, std::int64_t* compared = nullptr) const {
			const auto take = [&](std::int32_t id) {
				if (compared != nullptr) {
					++*compared;
				}
				return boxes[static_cast<std::size_t>(id)].meets(box) && visit(id);
			};
			double cellCount = 0.0;
			for (int level = 0; level < kLevels; ++level) {
				if (idsAt[static_cast<std::size_t>(level)] > 0) {
					const glm::dvec3 across(cellOf(level, box.high) - cellOf(level, box.low) + glm::i64vec3(1));
					cellCount += across.x * across.y * across.z;
				}
			}
			if (cellCount > static_cast<double>(boxes.size())) {
				for (std::int32_t id = 0; id < static_cast<std::int32_t>(boxes.size()); ++id) {
					if (take(id)) {
						return true;
					}
				}
				return false;
			}
			bool found = false;
			for (int level = 0; level < kLevels && !found; ++level) {
				if (idsAt[static_cast<std::size_t>(level)] == 0) {
					continue;
				}
				forEachCell(level, box, [&](std::uint32_t cell) {
					const std::int32_t* first = found ? nullptr : cells.find(cell);
					for (std::int32_t at = first == nullptr ? kNone : *first; at != kNone && !found;) {
						const Entry& entry = entries[static_cast<std::size_t>(at)];
						found = take(entry.id);
						at = entry.next;
					}
				});
			}
			return found;
		}

		// Adds every id whose box meets this one to `out`, some more than once.
		void find(const SpaceBox& box, std::vector<std::int32_t>& out, std::int64_t* compared = nullptr) const {
			any(
				box,
				[&out](std::int32_t id) {
					out.push_back(id);
					return false;
				},
				compared
			);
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
		static constexpr std::int32_t kNone = -1;
		static constexpr int		  kLevels = 32;
		static constexpr std::int64_t kSmallestCell = 256;
		static_assert((kSmallestCell << (kLevels - 1)) > 4 * kLargestPlanetRadiusMillimeters);

		// Meets nothing.
		static constexpr SpaceBox kNowhere{
			glm::i64vec3(std::numeric_limits<std::int64_t>::max()),
			glm::i64vec3(std::numeric_limits<std::int64_t>::min())
		};

		// One id in one cell's list.
		struct Entry {
			std::int32_t id = kNone;
			std::int32_t next = kNone;
		};

		struct AsItIs {
			std::uint64_t operator()(std::uint32_t cell) const { return cell; }
		};

		int levelFor(const SpaceBox& box) const {
			const glm::i64vec3 across = box.high - box.low;
			const std::int64_t side = std::max({across.x, across.y, across.z});
			int				   level = leastLevel;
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
						visit(static_cast<std::uint32_t>(std::hash<Place>{}(Place{x * kLevels + level, y, z})));
					}
				}
			}
		}

		PagedVector<SpaceBox>									boxes; // by id
		PagedVector<Entry>										entries;
		std::int32_t											freeEntry = kNone;
		IncrementalHashMap<std::uint32_t, std::int32_t, AsItIs> cells; // the first entry of each cell that has any
		std::array<std::int32_t, kLevels>						idsAt{};
		int														leastLevel = 0;
	};

} // namespace geometry::globe
