#include "PointIndex.h"

#include "../EntityPosition.h"

#include <algorithm>
#include <cassert>
#include <limits>
#include <numbers>

namespace ecs {

	namespace {

		/// The heap's order: the nearest on top, the lower id between equals.
		template <typename Found> bool fartherThan(const Found& first, const Found& second) {
			return first.meters != second.meters ? first.meters > second.meters : first.id > second.id;
		}

	} // namespace

	PointIndex::PointIndex(world::CellSize newCellSize)
		: cellSize(newCellSize) {}

	void PointIndex::insert(uint64_t id, world::WorldPoint point) {
		cells[world::WorldGrid::active().cell(point, cellSize)].push_back({.id = id, .point = point});
		++count;
	}

	void PointIndex::erase(uint64_t id, world::WorldPoint point) {
		const auto cell = cells.find(world::WorldGrid::active().cell(point, cellSize));
		if (cell == cells.end()) {
			return;
		}
		std::vector<Entry>& entries = cell->second;
		const auto			found = std::ranges::find(entries, id, &Entry::id);
		if (found == entries.end()) {
			return;
		}
		*found = entries.back();
		entries.pop_back();
		--count;
		if (entries.empty()) {
			cells.erase(cell);
		}
	}

	std::optional<uint64_t> PointIndex::anyId() const {
		for (const auto& [cell, entries] : cells) {
			if (!entries.empty()) {
				return entries.front().id;
			}
		}
		return std::nullopt;
	}

	void PointIndex::clear() {
		// A cell left empty since the last clear goes; the rest keep their storage for the points that come next, so a
		// caller refilling the index each pass allocates nothing for cells still in use.
		std::erase_if(cells, [](const auto& cell) { return cell.second.empty(); });
		for (auto& [cell, entries] : cells) {
			entries.clear();
		}
		count = 0;
	}

	void PointIndex::within(world::WorldPoint from, float meters, std::vector<uint64_t>& out) const {
		if (count == 0) {
			return;
		}
		const auto take = [&](const std::vector<Entry>& entries) {
			for (const Entry& entry : entries) {
				if (metersApart(from, entry.point) <= meters) {
					out.push_back(entry.id);
				}
			}
		};
		const world::WorldGrid&		   grid = world::WorldGrid::active();
		std::vector<world::WorldCell>& ring = ringCells;
		ring.clear();
		// A wide circle has more cells than are filled, and they aren't listed to find that out
		const double side = cellSize.meters();
		const bool	 isWide = std::numbers::pi * static_cast<double>(meters) * static_cast<double>(meters) >= static_cast<double>(cells.size()) * side * side;
		if (!isWide && static_cast<double>(meters) <= grid.widestSearchMeters()) {
			grid.cellsNear(from, meters, cellSize, ring);
		}
		if (ring.empty() || ring.size() >= cells.size()) {
			for (const auto& [cell, entries] : cells) {
				take(entries);
			}
			return;
		}
		for (const world::WorldCell& cell : ring) {
			if (const auto found = cells.find(cell); found != cells.end()) {
				take(found->second);
			}
		}
	}

	void PointIndex::nearestFirst(world::WorldPoint from, const std::function<bool(uint64_t id, float meters)>& visit) const {
		const PointIndex* const only = this;
		nearestFirst(std::span(&only, 1), from, visit);
	}

	void PointIndex::nearestFirst(
		std::span<const PointIndex* const> indexes, world::WorldPoint from, const std::function<bool(uint64_t id, float meters)>& visit
	) {
		if (indexes.empty()) {
			return;
		}
		const world::CellSize cellSize = indexes.front()->cellSize;
		// The first index's storage holds what all of them share.
		std::vector<Found>&				  heap = indexes.front()->heap;
		std::vector<world::WorldCell>&	  ring = indexes.front()->ringCells;
		const world::WorldGrid& grid = world::WorldGrid::active();
		const float				cellMeters = static_cast<float>(cellSize.meters());
		const double			reachMeters = grid.widestSearchMeters();
		const auto				farther = fartherThan<Found>;
		heap.clear();
		for (const PointIndex* index : indexes) {
			assert(index->cellSize.meters() == cellSize.meters() && "one ring is read in every index");
			index->readCells.clear();
		}
		const auto take = [&](const PointIndex& index, const world::WorldCell& cell, const std::vector<Entry>& entries) {
			index.readCells.insert(cell);
			for (const Entry& entry : entries) {
				heap.push_back({.meters = metersApart(from, entry.point), .id = entry.id});
				std::ranges::push_heap(heap, farther);
			}
		};
		float radius = cellMeters;
		while (true) {
			ring.clear();
			if (static_cast<double>(radius) <= reachMeters) {
				grid.cellsNear(from, radius, cellSize, ring);
			}
			bool allRead = true;
			for (const PointIndex* index : indexes) {
				if (ring.empty() || ring.size() >= index->cells.size()) {
					for (const auto& [cell, entries] : index->cells) {
						if (!index->readCells.contains(cell)) {
							take(*index, cell, entries);
						}
					}
					continue;
				}
				allRead = false;
				for (const world::WorldCell& cell : ring) {
					if (const auto found = index->cells.find(cell); found != index->cells.end() && !index->readCells.contains(cell)) {
						take(*index, cell, found->second);
					}
				}
			}
			// The ring holds every cell the circle touches, so every point nearer than its radius is read; the margin is the
			// float a distance is measured in.
			const float covered = allRead ? std::numeric_limits<float>::infinity() : radius - (0.001F + radius * 1e-6F);
			while (!heap.empty() && heap.front().meters <= covered) {
				std::ranges::pop_heap(heap, farther);
				const Found next = heap.back();
				heap.pop_back();
				if (!visit(next.id, next.meters)) {
					return;
				}
			}
			if (allRead) {
				return;
			}
			radius *= 2.0F;
		}
	}

} // namespace ecs
