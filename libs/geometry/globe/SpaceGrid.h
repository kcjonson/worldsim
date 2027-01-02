#pragma once

#include "../core/IntegerDivision.h"
#include "../core/PagedVector.h"
#include "PagedKeyMap.h"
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

	// Boxes by id: grids laid on the six faces of a cube round the planet, one for each fourfold size. An id is in the one
	// whose cells are at least as large as its box, in the up to four cells its box covers of each face it reaches: what is
	// near what on the ground is near on a face, and most of the space in a box is empty.
	//
	// Any two boxes that meet share a spot, and so the face it is on, which makes this right for any boxes at all.
	//
	// Each box is kept once. A cell keeps ids, each with its box as it lies in that cell in 256ths, so that most boxes that
	// don't meet the one asked about are never read. Cells are told apart by a hash alone: two that share one share a list, and
	// a box from the wrong cell is turned away by its own numbers.
	class SpaceGrid {
	  public:
		SpaceGrid() = default;

		// With no cells smaller than `leastCell` millimetres, for small things that are asked for from a wide box: one that
		// spans more cells than there are ids has to look at every id.
		explicit SpaceGrid(std::int64_t leastCell) {
			while (leastLevel < kLevels - 1 && sideAt(leastLevel) < leastCell) {
				++leastLevel;
			}
		}

		// For an id that isn't in it. Ids index an array, so they should be small.
		void insert(std::int32_t id, const SpaceBox& box) {
			while (boxes.size() <= static_cast<std::size_t>(id)) {
				boxes.push_back(kNowhere);
			}
			boxes.write(static_cast<std::size_t>(id)) = box;
			const int level = levelFor(box);
			++idsAt[static_cast<std::size_t>(level)];
			forEachFace(box, [&](int face) {
				const FaceBox flat = flatOn(face, box);
				return forEachCell(level, face, flat, [&](const Cell& cell) {
					add(cell.key, {id, partIn(cell, level, flat)});
					return false;
				});
			});
		}

		// For an id that is in it.
		void erase(std::int32_t id) {
			const SpaceBox box = boxes[static_cast<std::size_t>(id)];
			const int	   level = levelFor(box);
			--idsAt[static_cast<std::size_t>(level)];
			forEachFace(box, [&](int face) {
				return forEachCell(level, face, flatOn(face, box), [&](const Cell& cell) {
					take(cell.key, id);
					return false;
				});
			});
			boxes.write(static_cast<std::size_t>(id)) = kNowhere;
		}

		// The box an id in it was put in with.
		const SpaceBox& boxOf(std::int32_t id) const { return boxes[static_cast<std::size_t>(id)]; }

		// Calls `visit(id)` for every id whose box meets this one until it returns true, and returns whether it did. An id comes
		// once for each face that both boxes reach, so near an edge of the cube it can come again. Adds how many ids it looked at
		// to `compared`.
		template <typename Visit>
		bool any(const SpaceBox& box, const Visit& visit, std::int64_t* compared = nullptr) const {
			const auto count = [compared](std::int64_t looked) {
				if (compared != nullptr) {
					*compared += looked;
				}
			};
			double cellCount = 0.0;
			for (int level = leastLevel; level < kLevels; ++level) {
				if (idsAt[static_cast<std::size_t>(level)] > 0) {
					forEachFace(box, [&](int face) {
						const FaceBox flat = flatOn(face, box);
						cellCount += static_cast<double>(cellAt(level, flat.high[0]) - cellAt(level, flat.low[0]) + 1) *
									 static_cast<double>(cellAt(level, flat.high[1]) - cellAt(level, flat.low[1]) + 1);
						return false;
					});
				}
			}
			if (cellCount > static_cast<double>(boxes.size())) {
				count(static_cast<std::int64_t>(boxes.size()));
				for (std::int32_t id = 0; id < static_cast<std::int32_t>(boxes.size()); ++id) {
					if (boxes[static_cast<std::size_t>(id)].meets(box) && visit(id)) {
						return true;
					}
				}
				return false;
			}
			return forEachFace(box, [&](int face) {
				const FaceBox flat = flatOn(face, box);
				for (int level = leastLevel; level < kLevels; ++level) {
					if (idsAt[static_cast<std::size_t>(level)] == 0) {
						continue;
					}
					const std::array first{cellAt(level, flat.low[0]), cellAt(level, flat.low[1])};
					const bool		 found = forEachCell(level, face, flat, [&](const Cell& cell) {
						  std::int32_t at = cells.find(cell.key);
						  if (at == kNone) {
							  return false;
						  }
						  const Part asked = partIn(cell, level, flat);
						  while (at != kNone) {
							  const Entries& entries = lists[static_cast<std::size_t>(at)];
							  count(entries.count);
							  for (std::int32_t slot = 0; slot < entries.count; ++slot) {
								  const Entry& entry = entries.held[static_cast<std::size_t>(slot)];
								  if (!entry.part.meets(asked)) {
									  continue;
								  }
								  // From the first cell the two boxes share, and no other.
								  const SpaceBox& other = boxes[static_cast<std::size_t>(entry.id)];
								  const FaceBox	  otherFlat = flatOn(face, other);
								  if (other.meets(box) && cell.at[0] == std::max(first[0], cellAt(level, otherFlat.low[0])) &&
									  cell.at[1] == std::max(first[1], cellAt(level, otherFlat.low[1])) && visit(entry.id)) {
									  return true;
								  }
							  }
							  at = entries.next;
						  }
						  return false;
					  });
					if (found) {
						return true;
					}
				}
				return false;
			});
		}

		// The same for the boxes that hold one spot, in a fraction of the time: whatever holds the spot is in the
		// one cell of each size that the spot is in, on a face it is over. An id can come again where two of its cells share a hash.
		template <typename Visit>
		bool anyAt(const glm::i64vec3& spot, const Visit& visit) const {
			const SpaceBox box{spot, spot};
			int			   face = 0;
			forEachFace(box, [&face](int over) {
				face = over;
				return true;
			});
			const FaceBox flat = flatOn(face, box);
			for (int level = leastLevel; level < kLevels; ++level) {
				if (idsAt[static_cast<std::size_t>(level)] == 0) {
					continue;
				}
				const Cell	 cell = cellOf(level, face, cellAt(level, flat.low[0]), cellAt(level, flat.low[1]));
				std::int32_t at = cells.find(cell.key);
				if (at == kNone) {
					continue;
				}
				const Part asked = partIn(cell, level, flat);
				while (at != kNone) {
					const Entries& entries = lists[static_cast<std::size_t>(at)];
					for (std::int32_t slot = 0; slot < entries.count; ++slot) {
						const Entry& entry = entries.held[static_cast<std::size_t>(slot)];
						if (entry.part.meets(asked) && boxes[static_cast<std::size_t>(entry.id)].meets(box) && visit(entry.id)) {
							return true;
						}
					}
					at = entries.next;
				}
			}
			return false;
		}

		// Adds every id whose box meets this one to `out`, one near an edge of the cube more than once.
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
		static constexpr std::int32_t kNone = PagedKeyMap::kNone;
		static constexpr int		  kLevels = 15;
		static constexpr int		  kPartBits = 8;
		static constexpr int		  kLeastPartBits = 3; // of the smallest cells, which are 2 m
		static constexpr int		  partShift(int level) { return kLeastPartBits + 2 * level; }
		static constexpr int		  cellShift(int level) { return kPartBits + partShift(level); }
		static constexpr std::int64_t sideAt(int level) { return std::int64_t{1} << cellShift(level); }
		static_assert((std::int64_t{1} << (kPartBits + kLeastPartBits + 2 * (kLevels - 1))) > 4 * kLargestPlanetRadiusMillimeters);

		// Meets nothing.
		static constexpr SpaceBox kNowhere{
			glm::i64vec3(std::numeric_limits<std::int64_t>::max()),
			glm::i64vec3(std::numeric_limits<std::int64_t>::min())
		};

		// A box on a face, by the two axes the face runs along.
		struct FaceBox {
			std::array<std::int64_t, 2> low;
			std::array<std::int64_t, 2> high;
		};

		// The part of one in a cell, in 256ths of the cell.
		struct Part {
			std::array<std::uint8_t, 2> low;
			std::array<std::uint8_t, 2> high;

			bool meets(const Part& other) const {
				return low[0] <= other.high[0] && other.low[0] <= high[0] && low[1] <= other.high[1] && other.low[1] <= high[1];
			}
		};

		struct Entry {
			std::int32_t id = kNone;
			Part		 part{};
		};

		// Some of a cell's ids. Only a cell's first can have room left.
		struct Entries {
			static constexpr std::int32_t kMost = 3;

			std::array<Entry, kMost> held;
			std::int32_t			 count = 0;
			std::int32_t			 next = kNone;
		};

		struct Cell {
			std::array<std::int64_t, 2> at;
			std::uint64_t				key;
		};

		int levelFor(const SpaceBox& box) const {
			const glm::i64vec3 across = box.high - box.low;
			const std::int64_t side = std::max({across.x, across.y, across.z});
			int				   level = leastLevel;
			while (level < kLevels - 1 && sideAt(level) < side) {
				++level;
			}
			return level;
		}

		static std::int64_t cellAt(int level, std::int64_t number) { return number >> cellShift(level); }

		static FaceBox flatOn(int face, const SpaceBox& box) {
			const int first = face / 2 == 0 ? 1 : 0;
			const int second = face / 2 == 2 ? 1 : 2;
			return {{box.low[first], box.low[second]}, {box.high[first], box.high[second]}};
		}

		// Calls `visit(face)` for each face some spot of the box is over, until it returns true, and returns whether it did.
		template <typename Visit>
		static bool forEachFace(const SpaceBox& box, const Visit& visit) {
			// How near nothing a number of the box comes on each axis.
			std::array<std::int64_t, 3> least{};
			for (int axis = 0; axis < 3; ++axis) {
				least[static_cast<std::size_t>(axis)] = std::max({box.low[axis], std::int64_t{0}, -box.high[axis]});
			}
			for (int axis = 0; axis < 3; ++axis) {
				const std::int64_t others =
					std::max(least[static_cast<std::size_t>((axis + 1) % 3)], least[static_cast<std::size_t>((axis + 2) % 3)]);
				if ((box.high[axis] >= others && visit(2 * axis)) || (-box.low[axis] >= others && visit(2 * axis + 1))) {
					return true;
				}
			}
			return false;
		}

		// Sixteen cells to a neighbourhood, 4 by 4, each with four of its slots.
		static Cell cellOf(int level, int face, std::int64_t first, std::int64_t second) {
			const auto			which = static_cast<std::uint64_t>(level * 6 + face);
			const std::uint64_t round = mixOf(static_cast<std::uint64_t>(first >> 2), static_cast<std::uint64_t>(second >> 2), which);
			const std::uint64_t own = mixOf(static_cast<std::uint64_t>(first), static_cast<std::uint64_t>(second), which);
			const auto			within = static_cast<std::uint64_t>(((second & 3) << 2) | (first & 3));
			return {{first, second}, keyNear(round, (own & ~std::uint64_t{63}) | (within << 2U))};
		}

		template <typename Visit>
		static bool forEachCell(int level, int face, const FaceBox& box, const Visit& visit) {
			const std::int64_t endFirst = cellAt(level, box.high[0]);
			const std::int64_t endSecond = cellAt(level, box.high[1]);
			for (std::int64_t second = cellAt(level, box.low[1]); second <= endSecond; ++second) {
				for (std::int64_t first = cellAt(level, box.low[0]); first <= endFirst; ++first) {
					if (visit(cellOf(level, face, first, second))) {
						return true;
					}
				}
			}
			return false;
		}

		static Part partIn(const Cell& cell, int level, const FaceBox& box) {
			Part part{};
			for (std::size_t axis = 0; axis < 2; ++axis) {
				const std::int64_t start = cell.at[axis] << cellShift(level);
				part.low[axis] = static_cast<std::uint8_t>(std::max<std::int64_t>(box.low[axis] - start, 0) >> partShift(level));
				part.high[axis] = static_cast<std::uint8_t>(std::min<std::int64_t>((box.high[axis] - start) >> partShift(level), 255));
			}
			return part;
		}

		void add(std::uint64_t key, const Entry& entry) {
			std::int32_t first = cells.find(key);
			if (first == kNone || lists[static_cast<std::size_t>(first)].count == Entries::kMost) {
				std::int32_t at = freeList;
				if (at == kNone) {
					at = static_cast<std::int32_t>(lists.size());
					lists.push_back({});
				} else {
					freeList = lists[static_cast<std::size_t>(at)].next;
				}
				Entries& fresh = lists.write(static_cast<std::size_t>(at));
				fresh.count = 0;
				fresh.next = first;
				if (first == kNone) {
					cells.insert(key, at);
				} else {
					cells.change(key, at);
				}
				first = at;
			}
			Entries& entries = lists.write(static_cast<std::size_t>(first));
			entries.held[static_cast<std::size_t>(entries.count++)] = entry;
		}

		void take(std::uint64_t key, std::int32_t id) {
			const std::int32_t first = cells.find(key);
			assert(first != kNone);
			for (std::int32_t at = first; at != kNone; at = lists[static_cast<std::size_t>(at)].next) {
				for (std::int32_t slot = 0; slot < lists[static_cast<std::size_t>(at)].count; ++slot) {
					if (lists[static_cast<std::size_t>(at)].held[static_cast<std::size_t>(slot)].id != id) {
						continue;
					}
					Entries&	front = lists.write(static_cast<std::size_t>(first));
					const Entry last = front.held[static_cast<std::size_t>(--front.count)];
					lists.write(static_cast<std::size_t>(at)).held[static_cast<std::size_t>(slot)] = last;
					if (front.count == 0) {
						if (front.next == kNone) {
							cells.erase(key);
						} else {
							cells.change(key, front.next);
						}
						front.next = freeList;
						freeList = first;
					}
					return;
				}
			}
			assert(false && "SpaceGrid: an id that isn't in it");
		}

		PagedVector<SpaceBox>			  boxes; // by id
		PagedVector<Entries>			  lists;
		std::int32_t					  freeList = kNone;
		PagedKeyMap						  cells; // the first list of each cell that has any
		std::array<std::int32_t, kLevels> idsAt{};
		int								  leastLevel = 0;
	};

} // namespace geometry::globe
