#pragma once

#include "../core/IncrementalHashMap.h"
#include "../core/IntegerDivision.h"
#include "../core/PagedVector.h"
#include "../core/Period.h"
#include "../core/Vec2i64.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

// The patchable mesh's box grids (PatchableMesh.h), on their own so they can be tested.

namespace geometry::nav {

	inline std::uint64_t mixKey(std::uint64_t k) {
		k ^= k >> 33;
		k *= 0xFF51AFD7ED558CCDULL;
		k ^= k >> 33;
		k *= 0xC4CEB9FE1A85EC53ULL;
		return k ^ (k >> 33);
	}

	// Boxes by id, for point location and box queries: a grid per level, cell side
	// kBaseCell << level, every level's cells in one open-addressed hash table. An id
	// sits in the level whose cell is at least its box's larger side, in the up to
	// four cells its box overlaps.
	// With a period a box is held with its low x reduced, its high x that plus its width,
	// and a query reads the copies of its box a period either side as well.
	class BoxGrid {
	  public:
		static constexpr int		  kLevels	= 40;
		static constexpr std::int64_t kBaseCell = 256;

		std::int64_t period = 0;

		void insert(std::int32_t id, const Vec2i64& lo, const Vec2i64& hi);
		void erase(std::int32_t id, const Vec2i64& lo, const Vec2i64& hi);

		// Visits every id whose box overlaps the box, the box given in `scale` times mesh
		// space; an id in several cells the box overlaps is visited once per cell.
		template <typename Visit> void forEachInBox(const Vec2i64& lo, const Vec2i64& hi, std::int64_t scale, Visit visit) const;

		// forEachInBox at mesh scale, each id visited once, where forEachInBox first visits it.
		template <typename Visit> void forEachInBoxOnce(const Vec2i64& lo, const Vec2i64& hi, Visit visit) const;

		// Visits the ids whose box holds p (in `scale` times mesh space), finest level
		// first, until `visit` returns true. Each comes up once.
		template <typename Visit> void forEachAtPoint(const Vec2i64& p, std::int64_t scale, Visit visit) const;

		template <typename Visit> void forEachEntry(Visit visit) const;

		// The walk forEachInBox makes over each copy of its box: the box as given, uncut and
		// with no period, and every id overlapping it visited once per cell.
		template <typename Visit>
		void forEachInBoxPlane(const Vec2i64& lo, const Vec2i64& hi, std::int64_t scale, Visit& visit) const;

	  private:
		// A cell by level and full cell coordinates: no packing, so no coordinate the
		// mesh can hold aliases another cell.
		struct CellKey {
			std::int64_t x	   = 0;
			std::int64_t y	   = 0;
			std::int32_t level = -1;
			bool		 operator==(const CellKey&) const = default;
		};
		// The box rides along so a query rejects an entry without touching its owner.
		struct Entry {
			std::int32_t id = -1;
			Vec2i64		 lo;
			Vec2i64		 hi;
		};
		struct Cell {
			CellKey			   key;
			std::vector<Entry> entries;
			std::int32_t	   levelSlot = -1; // position in levelCells
		};

		static int levelFor(const Vec2i64& lo, const Vec2i64& hi);
		template <typename Entries, typename Visit>
		static void visitOverlapping(const Entries& entries, const Vec2i64& lo, const Vec2i64& hi, std::int64_t scale, Visit& visit) {
			for (const auto& e : entries) {
				if (e.lo.x * scale <= hi.x && lo.x <= e.hi.x * scale && e.lo.y * scale <= hi.y && lo.y <= e.hi.y * scale) {
					visit(e.id);
				}
			}
		}
		// The box with its low x reduced, as the grid holds it.
		void held(Vec2i64& lo, Vec2i64& hi) const;
		template <typename Visit>
		void forEachInBoxOncePlane(const Vec2i64& lo, const Vec2i64& hi, Visit& visit) const;
		template <typename Visit>
		bool		 forEachAtPointPlane(const Vec2i64& p, std::int64_t scale, int level, Visit& visit) const;
		std::int32_t find(const CellKey& key) const;
		std::int32_t findOrAdd(const CellKey& key);
		void				 dropCell(std::int32_t cell, int level);

		struct CellHash {
			std::uint64_t operator()(const CellKey& key) const;
		};
		IncrementalHashMap<CellKey, std::int32_t, CellHash> table; // cell by key
		PagedVector<Cell>								   cells;
		std::vector<std::int32_t>					   freeCells;
		std::array<PagedVector<std::int32_t>, kLevels> levelCells;
		std::uint64_t								   levelMask = 0; // levels holding any id
		// The largest high x any box has been held at, never lowered by an erase. Only a
		// query with a period reads it: a copy of its box past it, or wholly below zero,
		// meets nothing and is not read.
		std::int64_t heldHigh = 0;
	};

	inline int BoxGrid::levelFor(const Vec2i64& lo, const Vec2i64& hi) {
		const std::int64_t side	 = std::max(hi.x - lo.x, hi.y - lo.y);
		int				   level = 0;
		while (level < kLevels - 1 && (kBaseCell << level) < side) {
			++level;
		}
		return level;
	}

	inline std::uint64_t BoxGrid::CellHash::operator()(const CellKey& key) const {
		return mixKey(static_cast<std::uint64_t>(key.x) ^ mixKey(static_cast<std::uint64_t>(key.y) ^ (static_cast<std::uint64_t>(key.level) << 58)));
	}

	inline std::int32_t BoxGrid::find(const CellKey& key) const {
		const std::int32_t* cell = table.find(key);
		return cell != nullptr ? *cell : -1;
	}

	inline std::int32_t BoxGrid::findOrAdd(const CellKey& key) {
		if (const std::int32_t* found = table.find(key)) {
			return *found;
		}
		const int	 level = key.level;
		std::int32_t cell  = 0;
		if (!freeCells.empty()) {
			cell = freeCells.back();
			freeCells.pop_back();
		} else {
			cell = static_cast<std::int32_t>(cells.size());
			cells.emplace_back();
		}
		Cell& c		= cells[static_cast<std::size_t>(cell)];
		c.key		= key;
		c.levelSlot = static_cast<std::int32_t>(levelCells[static_cast<std::size_t>(level)].size());
		levelCells[static_cast<std::size_t>(level)].push_back(cell);
		levelMask |= std::uint64_t{1} << level;
		table.insert(key, cell);
		return cell;
	}

	inline void BoxGrid::dropCell(std::int32_t cell, int level) {
		table.erase(cells[static_cast<std::size_t>(cell)].key);
		PagedVector<std::int32_t>& onLevel = levelCells[static_cast<std::size_t>(level)];
		const std::int32_t		   slot	   = cells[static_cast<std::size_t>(cell)].levelSlot;
		onLevel[static_cast<std::size_t>(slot)]					  = onLevel.back();
		cells[static_cast<std::size_t>(onLevel.back())].levelSlot = slot;
		onLevel.pop_back();
		if (onLevel.empty()) {
			levelMask &= ~(std::uint64_t{1} << level);
		}
		cells[static_cast<std::size_t>(cell)].levelSlot = -1;
		freeCells.push_back(cell);
	}

	inline void BoxGrid::held(Vec2i64& lo, Vec2i64& hi) const {
		if (period != 0) {
			const std::int64_t shift = reduceX(lo.x, period) - lo.x;
			lo.x += shift;
			hi.x += shift;
		}
	}

	inline void BoxGrid::insert(std::int32_t id, const Vec2i64& boxLow, const Vec2i64& boxHigh) {
		Vec2i64 lo = boxLow;
		Vec2i64 hi = boxHigh;
		held(lo, hi);
		heldHigh				 = std::max(heldHigh, hi.x);
		const int		   level = levelFor(lo, hi);
		const std::int64_t side	 = kBaseCell << level;
		for (std::int64_t cy = geometry::floorDiv(lo.y, side); cy <= geometry::floorDiv(hi.y, side); ++cy) {
			for (std::int64_t cx = geometry::floorDiv(lo.x, side); cx <= geometry::floorDiv(hi.x, side); ++cx) {
				const std::int32_t cell = findOrAdd({cx, cy, level});
				cells[static_cast<std::size_t>(cell)].entries.push_back({id, lo, hi});
			}
		}
	}

	inline void BoxGrid::erase(std::int32_t id, const Vec2i64& boxLow, const Vec2i64& boxHigh) {
		Vec2i64 lo = boxLow;
		Vec2i64 hi = boxHigh;
		held(lo, hi);
		const int		   level = levelFor(lo, hi);
		const std::int64_t side	 = kBaseCell << level;
		for (std::int64_t cy = geometry::floorDiv(lo.y, side); cy <= geometry::floorDiv(hi.y, side); ++cy) {
			for (std::int64_t cx = geometry::floorDiv(lo.x, side); cx <= geometry::floorDiv(hi.x, side); ++cx) {
				const std::int32_t cell = find({cx, cy, level});
				assert(cell >= 0 && "BoxGrid: erasing from a cell that does not exist");
				std::vector<Entry>& entries = cells[static_cast<std::size_t>(cell)].entries;
				auto				pos		= std::find_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.id == id; });
				assert(pos != entries.end() && "BoxGrid: erasing an id the cell does not hold");
				*pos = entries.back();
				entries.pop_back();
				if (entries.empty()) {
					dropCell(cell, level);
				}
			}
		}
	}

	// Held boxes have their low x in [0, period) and are under a quarter of the period wide,
	// and a query box under half of it: the query moved into the first period, and the copies
	// a period either side, meet every held box its true place meets, each once. Held boxes
	// lie within zero and heldHigh, so a copy is read only there: one wholly outside is
	// skipped, and the rest is cut to that range, which meets the same boxes.
	template <typename Visit>
	inline void BoxGrid::forEachInBox(const Vec2i64& lo, const Vec2i64& hi, std::int64_t scale, Visit visit) const {
		if (period == 0) {
			forEachInBoxPlane(lo, hi, scale, visit);
			return;
		}
		const std::int64_t span	 = period * scale;
		const std::int64_t low	 = lo.x - geometry::floorDiv(lo.x, span) * span;
		const std::int64_t high	 = hi.x + (low - lo.x);
		const std::int64_t reach = heldHigh * scale;
		for (const std::int64_t copy : {-span, std::int64_t{0}, span}) {
			if (high + copy >= 0 && low + copy <= reach) {
				forEachInBoxPlane({std::max(low + copy, std::int64_t{0}), lo.y}, {std::min(high + copy, reach), hi.y}, scale, visit);
			}
		}
	}

	template <typename Visit>
	inline void BoxGrid::forEachInBoxPlane(const Vec2i64& lo, const Vec2i64& hi, std::int64_t scale, Visit& visit) const {
		for (int level = 0; level < kLevels; ++level) {
			if ((levelMask >> level & 1) == 0) {
				continue;
			}
			const PagedVector<std::int32_t>& onLevel = levelCells[static_cast<std::size_t>(level)];
			const std::int64_t				 side	 = (kBaseCell << level) * scale;
			const std::int64_t				 x0		 = geometry::floorDiv(lo.x, side);
			const std::int64_t				 x1		 = geometry::floorDiv(hi.x, side);
			const std::int64_t				 y0		 = geometry::floorDiv(lo.y, side);
			const std::int64_t				 y1		 = geometry::floorDiv(hi.y, side);
			const double					 span	 = static_cast<double>(x1 - x0 + 1) * static_cast<double>(y1 - y0 + 1);
			if (span > static_cast<double>(onLevel.size())) {
				for (std::int32_t cell : onLevel) {
					const Cell& c = cells[static_cast<std::size_t>(cell)];
					if (c.key.x >= x0 && c.key.x <= x1 && c.key.y >= y0 && c.key.y <= y1) {
						visitOverlapping(c.entries, lo, hi, scale, visit);
					}
				}
				continue;
			}
			for (std::int64_t cy = y0; cy <= y1; ++cy) {
				for (std::int64_t cx = x0; cx <= x1; ++cx) {
					const std::int32_t cell = find({cx, cy, level});
					if (cell >= 0) {
						visitOverlapping(cells[static_cast<std::size_t>(cell)].entries, lo, hi, scale, visit);
					}
				}
			}
		}
	}

	// With a period the ids are gathered from forEachInBox and visited ascending.
	template <typename Visit>
	inline void BoxGrid::forEachInBoxOnce(const Vec2i64& lo, const Vec2i64& hi, Visit visit) const {
		if (period == 0) {
			forEachInBoxOncePlane(lo, hi, visit);
			return;
		}
		std::vector<std::int32_t> ids;
		forEachInBox(lo, hi, 1, [&](std::int32_t id) { ids.push_back(id); });
		std::sort(ids.begin(), ids.end());
		ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
		for (const std::int32_t id : ids) {
			visit(id);
		}
	}

	// An id's box spans at most two cells a side on its level. Walking cells row by row, its
	// first visit is in the cell holding its box's low corner, or on the query's first row or
	// column; walking a level's list of cells, in whichever of its cells the query meets comes
	// first there.
	template <typename Visit>
	inline void BoxGrid::forEachInBoxOncePlane(const Vec2i64& lo, const Vec2i64& hi, Visit& visit) const {
		auto overlaps = [&](const Entry& entry) {
			return entry.lo.x <= hi.x && lo.x <= entry.hi.x && entry.lo.y <= hi.y && lo.y <= entry.hi.y;
		};
		for (int level = 0; level < kLevels; ++level) {
			if ((levelMask >> level & 1) == 0) {
				continue;
			}
			const PagedVector<std::int32_t>& onLevel = levelCells[static_cast<std::size_t>(level)];
			const std::int64_t				 side	 = kBaseCell << level;
			const std::int64_t				 x0		 = geometry::floorDiv(lo.x, side);
			const std::int64_t				 x1		 = geometry::floorDiv(hi.x, side);
			const std::int64_t				 y0		 = geometry::floorDiv(lo.y, side);
			const std::int64_t				 y1		 = geometry::floorDiv(hi.y, side);
			const double					 span	 = static_cast<double>(x1 - x0 + 1) * static_cast<double>(y1 - y0 + 1);
			if (span > static_cast<double>(onLevel.size())) {
				for (std::int32_t cell : onLevel) {
					const Cell& listed = cells[static_cast<std::size_t>(cell)];
					if (listed.key.x < x0 || listed.key.x > x1 || listed.key.y < y0 || listed.key.y > y1) {
						continue;
					}
					for (const Entry& entry : listed.entries) {
						if (!overlaps(entry)) {
							continue;
						}
						bool first = true;
						for (std::int64_t cellY = std::max(geometry::floorDiv(entry.lo.y, side), y0); cellY <= std::min(geometry::floorDiv(entry.hi.y, side), y1) && first; ++cellY) {
							for (std::int64_t cellX = std::max(geometry::floorDiv(entry.lo.x, side), x0); cellX <= std::min(geometry::floorDiv(entry.hi.x, side), x1) && first; ++cellX) {
								if (cellX != listed.key.x || cellY != listed.key.y) {
									first = cells[static_cast<std::size_t>(find({cellX, cellY, level}))].levelSlot > listed.levelSlot;
								}
							}
						}
						if (first) {
							visit(entry.id);
						}
					}
				}
				continue;
			}
			for (std::int64_t cellY = y0; cellY <= y1; ++cellY) {
				for (std::int64_t cellX = x0; cellX <= x1; ++cellX) {
					const std::int32_t cell = find({cellX, cellY, level});
					if (cell < 0) {
						continue;
					}
					for (const Entry& entry : cells[static_cast<std::size_t>(cell)].entries) {
						if (overlaps(entry) && (cellX == x0 || entry.lo.x >= cellX * side) && (cellY == y0 || entry.lo.y >= cellY * side)) {
							visit(entry.id);
						}
					}
				}
			}
		}
	}

	// With a period the point is moved into the first period and tried there and a period on,
	// where a held box that runs past the period's end holds it.
	template <typename Visit>
	inline void BoxGrid::forEachAtPoint(const Vec2i64& p, std::int64_t scale, Visit visit) const {
		const std::int64_t span = period * scale;
		const Vec2i64	   first = period == 0 ? p : Vec2i64{reduceX(p.x, span), p.y};
		for (int level = 0; level < kLevels; ++level) {
			if ((levelMask >> level & 1) == 0) {
				continue;
			}
			if (forEachAtPointPlane(first, scale, level, visit) ||
				(period != 0 && first.x + span <= heldHigh * scale && forEachAtPointPlane({first.x + span, first.y}, scale, level, visit))) {
				return;
			}
		}
	}

	template <typename Visit>
	bool BoxGrid::forEachAtPointPlane(const Vec2i64& p, std::int64_t scale, int level, Visit& visit) const {
		const std::int64_t side = (kBaseCell << level) * scale;
		const std::int32_t cell = find({geometry::floorDiv(p.x, side), geometry::floorDiv(p.y, side), level});
		if (cell < 0) {
			return false;
		}
		for (const Entry& e : cells[static_cast<std::size_t>(cell)].entries) {
			if (e.lo.x * scale <= p.x && p.x <= e.hi.x * scale && e.lo.y * scale <= p.y && p.y <= e.hi.y * scale && visit(e.id)) {
				return true;
			}
		}
		return false;
	}

	template <typename Visit>
	inline void BoxGrid::forEachEntry(Visit visit) const {
		for (const PagedVector<std::int32_t>& onLevel : levelCells) {
			for (std::int32_t cell : onLevel) {
				for (const Entry& e : cells[static_cast<std::size_t>(cell)].entries) {
					visit(e.id);
				}
			}
		}
	}

} // namespace geometry::nav
