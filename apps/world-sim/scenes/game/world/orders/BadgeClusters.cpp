#include "BadgeClusters.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <limits>
#include <tuple>

namespace world_sim {

	namespace {
		constexpr int64_t kChunkMeters = 512;
		// Past this many in a cell under two spacings wide, some two of them stand closer than the spacing: nine is the
		// most points a square two spacings on a side holds a spacing apart.
		constexpr std::size_t kMostClearInCell = 9;
	} // namespace

	world::CellSize badgeCellSize(float spacingPixels, float screenPixelsPerMeter) {
		const float spacingMeters = spacingPixels / screenPixelsPerMeter;
		int64_t		meters = 1;
		while (static_cast<float>(meters) < spacingMeters && meters < kChunkMeters) {
			meters *= 2;
		}
		return *world::CellSize::fromMillimeters(meters * 1000);
	}

	void BadgeClusters::begin(world::CellSize newCellSize, float spacingMeters, float diameterMeters) {
		assert(diameterMeters > 0.0F && spacingMeters >= diameterMeters);
		cellSize = newCellSize;
		spacing = spacingMeters;
		diameter = diameterMeters;
		entries.clear();
	}

	void BadgeClusters::add(world::WorldPoint place, uint32_t group, uint32_t badge) {
		entries.push_back({.cell = world::WorldGrid::active().cell(place, cellSize), .group = group, .badge = badge, .place = place});
	}

	void BadgeClusters::build() {
		const auto key = [](const Entry& entry) {
			return std::tuple(static_cast<int>(entry.cell.sheet), entry.cell.column, entry.cell.row, entry.group, entry.badge);
		};
		std::ranges::sort(entries, {}, key);
		merged.clear();
		memberBadges.clear();
		std::size_t start = 0;
		for (std::size_t index = 1; index <= entries.size(); ++index) {
			if (index == entries.size() || entries[index].cell != entries[start].cell || entries[index].group != entries[start].group) {
				mergeCell(std::span<const Entry>(entries).subspan(start, index - start));
				start = index;
			}
		}
	}

	void BadgeClusters::mergeCell(std::span<const Entry> cell) {
		bool clear = cell.size() <= kMostClearInCell;
		for (std::size_t index = 0; clear && index < cell.size(); ++index) {
			for (std::size_t other = index + 1; clear && other < cell.size(); ++other) {
				clear = glm::length(world::offset(cell[index].place, cell[other].place)) >= spacing;
			}
		}
		if (clear) {
			for (const Entry& entry : cell) {
				merged.push_back({
					.cell = entry.cell,
					.group = entry.group,
					.centre = entry.place,
					.count = 1,
					.firstMember = static_cast<uint32_t>(memberBadges.size()),
				});
				memberBadges.push_back(entry.badge);
			}
			return;
		}
		// From the cell's corner, which is on the millimetre lattice: a cell is a whole number of millimetres.
		const int64_t			side = cellSize.nanometers() / 1'000'000;
		const world::WorldPoint corner =
			world::WorldPoint::fromMillimeters(cell.front().cell.sheet, {cell.front().cell.column * side, cell.front().cell.row * side});
		glm::vec2 sum{0.0F};
		glm::vec2 low{std::numeric_limits<float>::max()};
		glm::vec2 high{std::numeric_limits<float>::lowest()};
		Cluster	  cluster{.cell = cell.front().cell, .group = cell.front().group, .count = static_cast<uint32_t>(cell.size())};
		cluster.firstMember = static_cast<uint32_t>(memberBadges.size());
		for (const Entry& entry : cell) {
			const glm::vec2 inCell = world::offset(corner, entry.place);
			sum += inCell;
			low = glm::min(low, inCell);
			high = glm::max(high, inCell);
			memberBadges.push_back(entry.badge);
		}
		// Held a radius in from each edge, so merged badges in neighbouring cells stand at least a diameter apart.
		const float		sideMeters = static_cast<float>(side) * 0.001F;
		const float		inset = std::min(diameter, sideMeters) * 0.5F;
		const glm::vec2 centre = glm::clamp(sum / static_cast<float>(cell.size()), glm::vec2(inset), glm::vec2(sideMeters - inset));
		cluster.centre = corner + centre;
		cluster.low = low - centre;
		cluster.high = high - centre;
		merged.push_back(cluster);
	}

} // namespace world_sim
