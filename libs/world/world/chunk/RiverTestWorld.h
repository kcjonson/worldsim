#pragma once

// A small generated world with one carved river, for tests and benchmarks that
// need real RiverNetwork2D geometry (trunk sub-segments, headwater and
// along-channel feeders) through GeneratedWorldSampler. SemiDesert everywhere:
// DesertGenerator never produces water, so any water comes from the river.

#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/GeneratedWorldSampler.h"
#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"
#include "world/planet/PlanetLocator.h"

#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/data/PlanetParams.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/grid/SphereGrid.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <unordered_set>
#include <utility>

namespace world::river_test {

inline constexpr uint32_t kSubdivision = 24; // ~300 km tiles
inline constexpr float kLand = 500.0F;

inline std::shared_ptr<worldgen::GeneratedWorld> makeSemiDesertWorld() {
	using namespace worldgen;
	auto world = std::make_shared<GeneratedWorld>();
	world->params.gridSubdivision = kSubdivision;
	world->params.seed = 0xDEADBEEFULL;
	setPlanet(*world, world->params);
	world->grid = std::make_shared<SphereGrid>(kSubdivision);
	world->data.allocate(world->grid->tileCount());
	world->seaLevelMeters = 0.0F;
	world->validFields = static_cast<uint32_t>(WorldField::Elevation) | static_cast<uint32_t>(WorldField::Biome) |
						 static_cast<uint32_t>(WorldField::Flags) | static_cast<uint32_t>(WorldField::FlowAccum) |
						 static_cast<uint32_t>(WorldField::Downhill);
	for (TileId t = 0; t < world->grid->tileCount(); ++t) {
		world->data.elevation[t] = kLand;
		world->data.biome[t] = static_cast<uint8_t>(Biome::SemiDesert);
	}
	return world;
}

// Flag a river chain from `source` toward `mouth` (flow 80, widening by 20 per
// tile), returning the source tile.
inline worldgen::TileId carveRiver(worldgen::GeneratedWorld& world, worldgen::TileId source, worldgen::TileId mouth) {
	using namespace worldgen;
	auto dot = [](const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
	const SphereGrid& grid = *world.grid;
	const Vec3d target = grid.tileCenter(mouth);
	std::unordered_set<TileId> visited;
	TileId cur = source;
	float flow = 80.0F; // wide enough channel to clearly rasterize
	for (int guard = 0; guard < 1000; ++guard) {
		if (cur == mouth || !visited.insert(cur).second) {
			break;
		}
		std::array<TileId, 6> nbrs{};
		const uint32_t count = grid.neighbors(cur, nbrs);
		int bestIdx = -1;
		double bestDot = -2.0;
		for (uint32_t i = 0; i < count; ++i) {
			const double d = dot(grid.tileCenter(nbrs[i]), target);
			if (d > bestDot) {
				bestDot = d;
				bestIdx = static_cast<int>(i);
			}
		}
		if (bestIdx < 0) {
			break;
		}
		world.data.flags[cur] |= kFlagRiver;
		world.data.flowAccum[cur] = flow;
		world.data.downhill[cur] = static_cast<uint8_t>(bestIdx);
		flow += 20.0F;
		cur = nbrs[static_cast<uint32_t>(bestIdx)];
	}
	return source;
}

// The world above with its river carved 40 degrees east from the tile whose centre lies nearest a chunk corner on
// the active grid's main sheet, of those within 50 degrees of the equator and clear of the seam: the source sits at
// the shared corner of four chunks, a few metres off it at most.
struct CarvedRiverWorld {
	std::shared_ptr<worldgen::GeneratedWorld> world;
	WorldPoint								  source; // the source tile's centre
	ChunkCoordinate							  corner; // the chunk south-east of the corner the source sits at

	// The chunk the given number of chunks east and south of `corner`.
	[[nodiscard]] ChunkCoordinate chunk(std::int32_t east, std::int32_t south) const {
		return WorldGrid::active().neighbor(corner, east, south).value();
	}
};

inline CarvedRiverWorld makeCarvedRiverWorld() {
	CarvedRiverWorld out;
	out.world = makeSemiDesertWorld();
	const worldgen::SphereGrid& grid = *out.world->grid;
	const double				radius = out.world->derived.planetRadiusMeters;
	const WorldGrid&			sheet = WorldGrid::active();
	const double				width = static_cast<double>(sheet.columnsAround()) * kChunkSize;
	worldgen::TileId			source = worldgen::kInvalidTile;
	double						nearest = kChunkSize;
	for (worldgen::TileId tile = 0; tile < grid.tileCount(); ++tile) {
		worldgen::LatLon place;
		grid.latLonOf(tile, place.latDeg, place.lonDeg);
		const worldgen::WorldPos2d at = sheet.sheetMapping(radius).toSheet(place);
		if (std::abs(place.latDeg) > 50.0 || at.x < width * 10.0 / 360.0 || at.x > width * 300.0 / 360.0) {
			continue;
		}
		const double offCorner =
			std::hypot(at.x - std::round(at.x / kChunkSize) * kChunkSize, at.y - std::round(at.y / kChunkSize) * kChunkSize);
		if (offCorner < nearest) {
			nearest = offCorner;
			source = tile;
		}
	}
	worldgen::LatLon sourcePlace;
	grid.latLonOf(source, sourcePlace.latDeg, sourcePlace.lonDeg);
	carveRiver(*out.world, source, grid.fromLatLon(sourcePlace.latDeg, sourcePlace.lonDeg + 40.0));
	out.source = pointAt(sheet, radius, sourcePlace);
	const glm::dvec2 inChunk = out.source.metersFromCorner();
	const ChunkCoordinate held = out.source.chunk();
	out.corner = sheet.neighbor(held, inChunk.x >= kChunkSize / 2.0 ? 1 : 0, inChunk.y >= kChunkSize / 2.0 ? 1 : 0).value();
	return out;
}

struct RealRiverWorld {
	uint64_t worldSeed = 0;
	std::map<std::pair<int32_t, int32_t>, std::unique_ptr<Chunk>> chunks;
};

// Chunks (-1..1, -1..0) from the carved-river world's corner, keyed by those steps: the source and ~1 km of
// trunk, through Chunk::generate. Built once per test process for the tests that read them.
inline const RealRiverWorld& realRiverWorld() {
	static const RealRiverWorld built = [] {
		const CarvedRiverWorld world = makeCarvedRiverWorld();
		const GeneratedWorldSampler sampler(world.world, WorldGrid::active());
		RealRiverWorld out;
		out.worldSeed = sampler.getWorldSeed();
		for (int32_t y = -1; y <= 0; ++y) {
			for (int32_t x = -1; x <= 1; ++x) {
				const ChunkCoordinate coord = world.chunk(x, y);
				auto chunk = std::make_unique<Chunk>(coord, sampler.sampleChunk(coord), sampler.getWorldSeed(), WorldGrid::active());
				chunk->generate();
				out.chunks[{x, y}] = std::move(chunk);
			}
		}
		return out;
	}();
	return built;
}

} // namespace world::river_test
