#include "ChunkHold.h"

#include "world/coordinates/WorldGrid.h"

#include <cmath>
#include <optional>

namespace world {

	ChunkSpan chunksWithin(WorldPoint point, float range) {
		const glm::dvec2 inChunk = point.metersFromCorner();
		const auto		 reach = static_cast<double>(range);
		const auto		 chunkMeters = static_cast<double>(kChunkWorldSize);
		auto			 first = [&](double at) { return static_cast<int32_t>(std::floor((at - reach) / chunkMeters)); };
		auto			 last = [&](double at) { return static_cast<int32_t>(std::ceil((at + reach) / chunkMeters)) - 1; };
		return {point.chunk(), first(inChunk.x), first(inChunk.y), last(inChunk.x), last(inChunk.y)};
	}

	void appendSpan(const WorldGrid& grid, const ChunkSpan& span, std::vector<ChunkCoordinate>& out) {
		for (int32_t row = span.firstRowStep; row <= span.lastRowStep; ++row) {
			for (int32_t column = span.firstColumnStep; column <= span.lastColumnStep; ++column) {
				if (const std::optional<ChunkCoordinate> chunk = grid.neighbor(span.center, column, row)) {
					out.push_back(*chunk);
				}
			}
		}
	}

} // namespace world
