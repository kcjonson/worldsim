#include "PlanetGround.h"

#include <worldgen/globe/GroundArea.h>

#include <utility>
#include <vector>

namespace world {

	PlanetGround::PlanetGround(std::shared_ptr<const worldgen::GeneratedWorld> world, std::shared_ptr<const globe::GroundChunks> chunks)
		: allChunks(std::move(chunks)),
		  planetBiomes(world),
		  planetWater(std::move(world)) {}

	worldgen::globe::WaterNear PlanetGround::waterNear(globe::ChunkName name) const {
		std::vector<geometry::globe::Place> border;
		for (const globe::MeshPoint& point : allChunks->border(name)) {
			border.push_back(allChunks->mesh().place(point));
		}
		return planetWater.around(
			worldgen::globe::areaRound(planetWater.planet(), allChunks->frame(name).origin(), border, globe::kChunkWaterMeters)
		);
	}

	globe::ChunkGround PlanetGround::make(globe::ChunkName name) const {
		const worldgen::globe::WaterNear near = waterNear(name);
		return globe::makeChunkGround(
			{.chunks = *allChunks, .planet = planetBiomes, .water = near.deep, .name = name, .wadedWater = near.waded}
		);
	}

	globe::ChunkWater PlanetGround::makeWater(globe::ChunkName name) const {
		const worldgen::globe::WaterNear near = waterNear(name);
		return globe::makeChunkWater(
			{.chunks = *allChunks, .planet = planetBiomes, .water = near.deep, .name = name, .wadedWater = near.waded}
		);
	}

} // namespace world
