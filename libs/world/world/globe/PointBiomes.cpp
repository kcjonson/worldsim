#include "PointBiomes.h"

#include <algorithm>
#include <iterator>

namespace world::globe {

	PointBiomes::PointBiomes(const MeshWindow& window, const MeshWindow& kept, const std::vector<Biome>& biomes)
		: points(kept) {
		if (biomes.size() > 1) {
			for (std::int64_t row = points.firstRow(); row <= points.lastRow(); ++row) {
				rowStarts.push_back(static_cast<std::uint32_t>(steps.size()));
				const MeshWindow::Run& run = points.run(row);
				const MeshWindow::Run& all = window.run(row);
				std::int64_t		   inAll = all.within(run.first);
				for (std::int64_t i = 0; i < run.count; ++i, ++inAll) {
					inAll = inAll == all.points ? 0 : inAll; // round a pole
					const Biome biome = biomes[all.offset + static_cast<std::size_t>(inAll)];
					if (i == 0 || biome != steps.back().biome) {
						steps.push_back({.from = static_cast<std::uint16_t>(i), .biome = biome});
					}
				}
			}
			rowStarts.push_back(static_cast<std::uint32_t>(steps.size()));
		}
		if (std::ranges::all_of(steps, [&](const Step& step) { return step.biome == steps.front().biome; })) {
			steps = {{.from = 0, .biome = biomes.front()}};
			rowStarts.clear();
		}
		rowStarts.shrink_to_fit();
		steps.shrink_to_fit();
	}

	Biome PointBiomes::at(const MeshPoint& point) const {
		if (isOne()) {
			return first();
		}
		const auto row = static_cast<std::size_t>(point.row - points.firstRow());
		const auto within = static_cast<std::uint16_t>(points.run(point.row).within(point.index));
		const auto end = steps.begin() + rowStarts[row + 1];
		return std::prev(std::upper_bound(
							 steps.begin() + rowStarts[row], end, within, [](std::uint16_t at, const Step& step) { return at < step.from; }
						 )
		)->biome;
	}

	std::size_t PointBiomes::bytes() const {
		return static_cast<std::size_t>(points.lastRow() - points.firstRow() + 1) * sizeof(MeshWindow::Run) +
			   rowStarts.capacity() * sizeof(std::uint32_t) + steps.capacity() * sizeof(Step);
	}

} // namespace world::globe
