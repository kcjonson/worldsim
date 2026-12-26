#include "BadgeClusters.h"

#include <ecs/EntityPosition.h>
#include <globe/Place.h>
#include <math/DeterministicMath.h>
#include <world/coordinates/WorldGrid.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <numbers>
#include <tuple>

namespace world_sim {

	namespace {
		constexpr int64_t kWidestCellMeters = 512;
		// Past this many in a cell under two spacings wide, some two of them stand closer than the spacing: nine is the
		// most points a square two spacings on a side holds a spacing apart.
		constexpr std::size_t kMostClearInCell = 9;
	} // namespace

	double badgeCellMeters(float spacingPixels, float screenPixelsPerMeter) {
		const float spacingMeters = spacingPixels / screenPixelsPerMeter;
		int64_t		meters = 1;
		while (static_cast<float>(meters) < spacingMeters && meters < kWidestCellMeters) {
			meters *= 2;
		}
		return static_cast<double>(meters);
	}

	void BadgeClusters::begin(double cellMeters, float spacingMeters, float diameterMeters) {
		assert(diameterMeters > 0.0F && spacingMeters >= diameterMeters);
		rows.emplace(world::WorldGrid::active().planet(), cellMeters);
		spacing = spacingMeters;
		diameter = diameterMeters;
		entries.clear();
	}

	BadgeClusters::Cell BadgeClusters::cellAt(world::WorldPoint place) const {
		namespace det_math = foundation::det_math;
		const glm::dvec3 toward(geometry::globe::directionOf(place.place()));
		const double	 latitude = det_math::atan2(toward.z, std::sqrt(toward.x * toward.x + toward.y * toward.y));
		const int64_t	 row = rows->rowsRound(latitude * rows->radiusMeters()).row;
		// What is left between the last whole row and the pole is one round cell.
		if (rows->isPole(row) || rows->isPole(row + 1)) {
			return {.row = row, .number = 0};
		}
		const double  longitude = det_math::atan2(toward.y, toward.x);
		const double  turn = longitude / (2.0 * std::numbers::pi) + (longitude < 0.0 ? 1.0 : 0.0);
		const int64_t cells = rows->pointsIn(row);
		return {.row = row, .number = std::min(static_cast<int64_t>(turn * static_cast<double>(cells)), cells - 1)};
	}

	BadgeClusters::Room BadgeClusters::roomIn(Cell cell) const {
		const auto	 placeAt = [this](double north, double turn) -> world::WorldPoint {
			  constexpr double kDegrees = 180.0 / std::numbers::pi;
			  return geometry::globe::placeAtLatitudeLongitude(
				  world::WorldGrid::active().planet(), north / rows->radiusMeters() * kDegrees, turn * 360.0
			  );
		};
		// A radius in from each edge, so merged badges in neighbouring cells stand at least a diameter apart.
		const double radius = static_cast<double>(diameter) * 0.5;
		const double south = rows->northMeters(cell.row);
		const double north = rows->northMeters(cell.row + 1);
		if (rows->isPole(cell.row) || rows->isPole(cell.row + 1)) {
			const double aside = std::max((north - south - radius) / std::numbers::sqrt2, 0.0);
			return {.middle = placeAt(rows->isPole(cell.row) ? south : north, 0.0), .reach = glm::vec2(static_cast<float>(aside))};
		}
		const double cells = static_cast<double>(rows->pointsIn(cell.row));
		const double fromPole = rows->poleMeters() - std::max(std::abs(south), std::abs(north)); // of the side nearer it
		const double halfTurn = std::numbers::pi / cells;
		const double halfWidth = rows->radiusMeters() * std::sin(fromPole / rows->radiusMeters()) * std::sin(halfTurn);
		// The side farther from the pole bends up into the cell at its corners.
		const double bend = (fromPole + north - south) * (1.0 - std::cos(halfTurn));
		return {
			.middle = placeAt((south + north) * 0.5, (static_cast<double>(cell.number) + 0.5) / cells),
			.reach = glm::vec2(glm::max(glm::dvec2(halfWidth, (north - south) * 0.5 - bend) - radius, glm::dvec2(0.0))),
		};
	}

	void BadgeClusters::add(world::WorldPoint place, uint32_t group, uint32_t badge) {
		entries.push_back({.cell = cellAt(place), .group = group, .badge = badge, .place = place});
	}

	void BadgeClusters::build() {
		const auto key = [](const Entry& entry) { return std::tuple(entry.cell, entry.group, entry.badge); };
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
				clear = ecs::metersApart(cell[index].place, cell[other].place) >= spacing;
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
		const auto [middle, reach] = roomIn(cell.front().cell);
		glm::vec2 sum{0.0F};
		glm::vec2 low{std::numeric_limits<float>::max()};
		glm::vec2 high{std::numeric_limits<float>::lowest()};
		Cluster	  cluster{.cell = cell.front().cell, .group = cell.front().group, .count = static_cast<uint32_t>(cell.size())};
		cluster.firstMember = static_cast<uint32_t>(memberBadges.size());
		for (const Entry& entry : cell) {
			const glm::vec2 inCell = world::offset(middle, entry.place);
			sum += inCell;
			low = glm::min(low, inCell);
			high = glm::max(high, inCell);
			memberBadges.push_back(entry.badge);
		}
		const glm::vec2 centre = glm::clamp(sum / static_cast<float>(cell.size()), -reach, reach);
		cluster.centre = middle + centre;
		cluster.low = low - centre;
		cluster.high = high - centre;
		merged.push_back(cluster);
	}

} // namespace world_sim
