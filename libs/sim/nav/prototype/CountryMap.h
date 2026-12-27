#pragma once

#include "Country.h"

#include <globe/Frame.h>
#include <world/globe/ChunksNear.h>
#include <world/globe/GroundChunks.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <unordered_map>
#include <vector>

// Finds what is where in a country. Metres are east and south of its centre.

namespace prototype {

	class CountryMap {
	  public:
		explicit CountryMap(const Country& country);
		CountryMap(const CountryMap&) = delete;
		CountryMap& operator=(const CountryMap&) = delete;

		const Country&				  country() const { return land; }
		const geometry::globe::Frame& frame() const { return flat; }

		// The indices of the chunks with ground within so many metres of a place. Throws for one the country hasn't.
		std::vector<std::int32_t> chunksNear(const geometry::globe::Place& place, double meters);

		std::int32_t chunkAt(const geometry::globe::Place& place) const; // -1 for one the country hasn't

		// Every solid thing whose place is within so many metres, and a few more.
		template <typename Visit>
		void eachObstacleNear(const glm::dvec2& at, double meters, const Visit& visit) const {
			const Cell low = cellOf(at - glm::dvec2(meters));
			const Cell high = cellOf(at + glm::dvec2(meters));
			for (std::int32_t y = low.y; y <= high.y; ++y) {
				for (std::int32_t x = low.x; x <= high.x; ++x) {
					const auto cell = static_cast<std::size_t>(y) * static_cast<std::size_t>(cellsAcross) + static_cast<std::size_t>(x);
					for (std::int32_t slot = cellStart[cell]; slot < cellStart[cell + 1]; ++slot) {
						visit(*inCells[static_cast<std::size_t>(slot)]);
					}
				}
			}
		}
		const nav::globe::Obstacle* obstacle(const nav::globe::ObstacleKey& key) const;

		bool isWater(const glm::dvec2& at) const; // deep water
		// Whether a disc round a place is off water and everything solid, the huts' ground included.
		bool isClear(const glm::dvec2& at, double radiusMeters) const;

	  private:
		struct Cell {
			std::int32_t x;
			std::int32_t y;
		};
		Cell cellOf(const glm::dvec2& at) const;

		struct FlatRing {
			std::vector<glm::dvec2> corners;
			glm::dvec2				low;
			glm::dvec2				high;
		};
		static bool holds(const FlatRing& ring, const glm::dvec2& at);

		static constexpr double kCellMeters = 8.0;

		const Country&											 land;
		geometry::globe::Frame									 flat;
		world::globe::GroundChunks								 allChunks;
		world::globe::ChunkBorders								 borders;
		std::unordered_map<world::globe::ChunkName, std::int32_t> indexOf;
		double													 halfAcross = 0.0;
		std::int32_t											 cellsAcross = 0;
		std::vector<std::int32_t>								 cellStart;
		std::vector<const nav::globe::Obstacle*>				 inCells;
		std::vector<std::vector<FlatRing>>						 waterOf; // by chunk
		std::vector<glm::dvec2>									 middleOf;
	};

} // namespace prototype
