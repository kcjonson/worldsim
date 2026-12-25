#pragma once

// A dry planet of one biome, for the tests of what is placed on it.

#include "PlacementExecutor.h"
#include "globe/PlantPlacement.h"

#include "assets/AssetRegistry.h"

#include <world/chunk/SurfaceFieldParams.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundChunks.h>
#include <world/globe/GroundKeeper.h>
#include <world/globe/GroundTestWorld.h>
#include <world/planet/PlanetGround.h>
#include <worldgen/data/Biome.h>
#include <worldgen/data/WorldData.h>

#include <cstdint>
#include <memory>

namespace assets::testing {

	inline std::shared_ptr<const world::PlanetGround> dryPlanet(worldgen::Biome biome) {
		using worldgen::WorldField;
		const geometry::globe::Planet&			   planet = world::WorldGrid::active().planet();
		std::shared_ptr<worldgen::GeneratedWorld> made = world::globe::test_support::makeUniform(planet, biome);
		made->validFields |= static_cast<std::uint32_t>(WorldField::FlowAccum) | static_cast<std::uint32_t>(WorldField::Downhill) |
							 static_cast<std::uint32_t>(WorldField::Precipitation);
		return std::make_shared<const world::PlanetGround>(std::move(made), std::make_shared<const world::globe::GroundChunks>(planet));
	}

	// What places the chunk, with the registry's definitions as they are now.
	inline ChunkPlacementContext contextOn(
		const std::shared_ptr<const world::PlanetGround>& planet, const PlacementExecutor& executor, world::ChunkCoordinate chunk, std::uint64_t worldSeed
	) {
		const world::SurfaceFieldParams field = world::defaultSurfaceFieldParams(worldSeed);
		return {
			.coord = chunk,
			.worldSeed = worldSeed,
			.planet = planet,
			.ground = std::make_shared<const world::globe::KeptGround>(*planet->chunks(), planet->make(chunk), field),
			.field = field,
			.plants = std::make_shared<const globe::PlantPlacement>(globe::PlantPlacement::Args{
				.registry = AssetRegistry::Get(), .spawnOrder = executor.getSpawnOrder(), .chunks = *planet->chunks(), .worldSeed = worldSeed
			}),
		};
	}

} // namespace assets::testing
