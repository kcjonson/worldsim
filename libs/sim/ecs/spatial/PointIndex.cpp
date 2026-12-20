#include "PointIndex.h"

#include "../EntityPosition.h"

#include <algorithm>
#include <limits>
#include <unordered_set>

namespace ecs {

	namespace {

		struct Found {
			float	 meters = 0.0F;
			uint64_t id = 0;
		};

		/// The heap's order: the nearest on top, the lower id between equals.
		bool fartherThan(const Found& a, const Found& b) {
			return a.meters != b.meters ? a.meters > b.meters : a.id > b.id;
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

	void PointIndex::clear() {
		cells.clear();
		count = 0;
	}

	void PointIndex::nearestFirst(world::WorldPoint from, const std::function<bool(uint64_t id, float meters)>& visit) const {
		if (count == 0) {
			return;
		}
		const world::WorldGrid& grid = world::WorldGrid::active();
		const float				cellMeters = static_cast<float>(static_cast<double>(cellSize.nanometers()) * 1e-9);
		const double			reachMeters = static_cast<double>(grid.frameReachNanometers()) * 1e-9;
		std::unordered_set<world::WorldCell> read;
		std::vector<Found>					 heap;
		const auto							 take = [&](const world::WorldCell& cell, const std::vector<Entry>& entries) {
			  read.insert(cell);
			  for (const Entry& entry : entries) {
				  heap.push_back({.meters = metersApart(from, entry.point), .id = entry.id});
				  std::ranges::push_heap(heap, fartherThan);
			  }
		};
		float radius = cellMeters;
		bool  allRead = false;
		while (true) {
			std::vector<world::WorldCell> ring;
			if (static_cast<double>(radius) <= reachMeters) {
				ring = grid.cellsNear(from, radius, cellSize);
			}
			allRead = ring.empty() || ring.size() >= cells.size();
			if (allRead) {
				for (const auto& [cell, entries] : cells) {
					if (!read.contains(cell)) {
						take(cell, entries);
					}
				}
			} else {
				for (const world::WorldCell& cell : ring) {
					if (const auto found = cells.find(cell); found != cells.end() && !read.contains(cell)) {
						take(cell, found->second);
					}
				}
			}
			// Every point nearer than the ring's radius is in a cell it read; a cell's width short of it leaves room for the
			// float the distance is measured in.
			const float covered = allRead ? std::numeric_limits<float>::infinity() : radius - cellMeters;
			while (!heap.empty() && heap.front().meters <= covered) {
				std::ranges::pop_heap(heap, fartherThan);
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
