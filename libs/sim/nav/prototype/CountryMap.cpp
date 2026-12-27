#include "CountryMap.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace prototype {

	using geometry::globe::Place;
	using nav::globe::Obstacle;

	namespace {
		constexpr double kChunkReachMeters = 420.0; // from its middle to its farthest corner, and more
	}

	CountryMap::CountryMap(const Country& country)
		: land(country),
		  flat(country.planet, country.centre),
		  allChunks(country.planet),
		  borders(allChunks) {
		for (std::size_t at = 0; at < country.chunks.size(); ++at) {
			const CountryChunk& chunk = country.chunks[at];
			indexOf.emplace(chunk.name, static_cast<std::int32_t>(at));
			middleOf.push_back(flat.toMeters(chunk.middle));
			std::vector<FlatRing>& rings = waterOf.emplace_back();
			for (const geometry::globe::NavOutline& water : chunk.water) {
				if (water.coverOnly) {
					continue; // it can be waded
				}
				FlatRing ring{.corners = {}, .low = glm::dvec2(1.0e9), .high = glm::dvec2(-1.0e9)};
				for (const Place& corner : water.ring) {
					ring.corners.push_back(flat.toMeters(corner));
					ring.low = glm::min(ring.low, ring.corners.back());
					ring.high = glm::max(ring.high, ring.corners.back());
				}
				rings.push_back(std::move(ring));
			}
			if (chunk.hasObstacles) {
				halfAcross = std::max({halfAcross, std::abs(middleOf.back().x), std::abs(middleOf.back().y)});
			}
		}
		halfAcross += kChunkReachMeters;
		cellsAcross = static_cast<std::int32_t>(std::ceil(2.0 * halfAcross / kCellMeters)) + 1;
		cellStart.assign(static_cast<std::size_t>(cellsAcross) * static_cast<std::size_t>(cellsAcross) + 1, 0);
		std::vector<std::pair<std::size_t, const Obstacle*>> placed;
		for (const CountryChunk& chunk : country.chunks) {
			for (const Obstacle& obstacle : chunk.obstacles) {
				const Cell cell = cellOf(flat.toMeters(obstacle.key.place));
				placed.emplace_back(
					static_cast<std::size_t>(cell.y) * static_cast<std::size_t>(cellsAcross) + static_cast<std::size_t>(cell.x), &obstacle
				);
			}
		}
		std::ranges::stable_sort(placed, {}, [](const auto& each) { return each.first; });
		for (const auto& [cell, obstacle] : placed) {
			++cellStart[cell + 1];
			inCells.push_back(obstacle);
		}
		for (std::size_t cell = 1; cell < cellStart.size(); ++cell) {
			cellStart[cell] += cellStart[cell - 1];
		}
	}

	CountryMap::Cell CountryMap::cellOf(const glm::dvec2& at) const {
		const auto along = [this](double meters) {
			return std::clamp(static_cast<std::int32_t>(std::floor((meters + halfAcross) / kCellMeters)), 0, cellsAcross - 1);
		};
		return {along(at.x), along(at.y)};
	}

	std::vector<std::int32_t> CountryMap::chunksNear(const Place& place, double meters) {
		std::vector<std::int32_t> found;
		for (const world::globe::ChunkNear& chunk : world::globe::chunksNear(borders, std::span(&place, 1), meters)) {
			const auto known = indexOf.find(chunk.name);
			if (known == indexOf.end()) {
				throw std::runtime_error("the play leaves the recorded country");
			}
			found.push_back(known->second);
		}
		return found;
	}

	std::int32_t CountryMap::chunkAt(const Place& place) const {
		const auto known = indexOf.find(allChunks.chunkAt(place));
		return known == indexOf.end() ? -1 : known->second;
	}

	const Obstacle* CountryMap::obstacle(const nav::globe::ObstacleKey& key) const {
		const Obstacle* found = nullptr;
		eachObstacleNear(flat.toMeters(key.place), 0.01, [&](const Obstacle& each) { found = each.key == key ? &each : found; });
		return found;
	}

	bool CountryMap::holds(const FlatRing& ring, const glm::dvec2& at) {
		if (at.x < ring.low.x || at.y < ring.low.y || at.x > ring.high.x || at.y > ring.high.y) {
			return false;
		}
		bool isIn = false;
		for (std::size_t i = 0, last = ring.corners.size() - 1; i < ring.corners.size(); last = i++) {
			const glm::dvec2& a = ring.corners[i];
			const glm::dvec2& b = ring.corners[last];
			if ((a.y > at.y) != (b.y > at.y) && at.x < (b.x - a.x) * (at.y - a.y) / (b.y - a.y) + a.x) {
				isIn = !isIn;
			}
		}
		return isIn;
	}

	bool CountryMap::isWater(const glm::dvec2& at) const {
		for (std::size_t chunk = 0; chunk < waterOf.size(); ++chunk) {
			const glm::dvec2 gap = glm::abs(middleOf[chunk] - at);
			if (waterOf[chunk].empty() || std::max(gap.x, gap.y) > kChunkReachMeters) {
				continue;
			}
			if (std::ranges::count_if(waterOf[chunk], [&](const FlatRing& ring) { return holds(ring, at); }) % 2 == 1) {
				return true;
			}
		}
		return false;
	}

	bool CountryMap::isClear(const glm::dvec2& at, double radiusMeters) const {
		for (const Building& building : land.buildings) {
			const glm::dvec2 gap = glm::abs(flat.toMeters(building.middle) - at);
			if (gap.x < 3.5 + radiusMeters && gap.y < 3.0 + radiusMeters) {
				return false;
			}
		}
		bool isFree = true;
		eachObstacleNear(at, land.obstacleReachMeters + radiusMeters, [&](const Obstacle& obstacle) {
			if (!isFree) {
				return;
			}
			FlatRing ring{.corners = {}, .low = glm::dvec2(-1.0e9), .high = glm::dvec2(1.0e9)};
			for (const Place& corner : obstacle.outline.ring) {
				ring.corners.push_back(flat.toMeters(corner));
			}
			for (std::size_t i = 0, last = ring.corners.size() - 1; i < ring.corners.size(); last = i++) {
				const glm::dvec2 edge = ring.corners[i] - ring.corners[last];
				const double	 along = std::clamp(glm::dot(at - ring.corners[last], edge) / std::max(glm::dot(edge, edge), 1.0e-12), 0.0, 1.0);
				isFree = isFree && glm::length(ring.corners[last] + edge * along - at) > radiusMeters;
			}
			isFree = isFree && !holds(ring, at);
		});
		if (!isFree) {
			return false;
		}
		for (int turn = 0; turn < 8; ++turn) {
			const double angle = turn * 0.785398163397448;
			if (isWater(at + glm::dvec2(std::cos(angle), std::sin(angle)) * (radiusMeters + 0.3))) {
				return false;
			}
		}
		return !isWater(at);
	}

} // namespace prototype
