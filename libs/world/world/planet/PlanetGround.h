#pragma once

#include "world/globe/ChunkGround.h"
#include "world/globe/GroundChunks.h"

#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/globe/PlanetBiomes.h>
#include <worldgen/globe/PlanetWater.h>

#include <memory>

namespace world {

	// A generated planet's ground, chunk by chunk, with its rivers and ponds. For any thread.
	class PlanetGround {
	  public:
		PlanetGround(std::shared_ptr<const worldgen::GeneratedWorld> world, std::shared_ptr<const globe::GroundChunks> chunks);

		// What the chunk's ground is made with.
		worldgen::globe::WaterNear waterNear(globe::ChunkName name) const;
		globe::ChunkGround		   make(globe::ChunkName name) const;
		globe::ChunkWater		   makeWater(globe::ChunkName name) const; // make's, and nothing else

		const std::shared_ptr<const globe::GroundChunks>& chunks() const { return allChunks; }
		const worldgen::globe::PlanetBiomes&			  biomes() const { return planetBiomes; }
		const worldgen::globe::PlanetWater&				  water() const { return planetWater; }

	  private:
		std::shared_ptr<const globe::GroundChunks> allChunks;
		worldgen::globe::PlanetBiomes			   planetBiomes;
		worldgen::globe::PlanetWater			   planetWater;
	};

} // namespace world
