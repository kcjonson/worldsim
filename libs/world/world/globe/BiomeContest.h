#pragma once

#include "GroundMesh.h"
#include "GroundRules.h"
#include "MeshWindow.h"

#include <worldgen/globe/PlanetBiomes.h>

#include <cstdint>
#include <vector>

namespace world::globe {

	// Where the biomes of a window end, in metres: positive inside. Each biome has its share of the planet there plus its
	// own waves, and the highest has the ground, as in ChunkBiomes. Biomes with the same rules hold ground as one.
	struct BiomeRegions {
		struct Region {
			const GroundRules* rules = nullptr;
			std::vector<float> meters; // empty when no other has any of the window
		};
		// Which land it would be were there no water, so that the ground goes on under a shore.
		std::vector<Region> land;
		// And which water, were there no land.
		std::vector<Region> water;
		// Into the sea, a lake, or a wetland. Empty when all of the window is one or the other.
		std::vector<float> sea;
		bool			   allWater = false;

		// The biome at each point: in a sea, lake, or wetland the water's, and elsewhere the land's, under a river too. One for
		// all where all of the window has the same.
		std::vector<Biome> biomes;

		std::int64_t noiseSamples = 0;
	};

	struct BiomeRegionsArgs {
		const GroundMesh&					 mesh;
		const MeshWindow&					 window;
		const worldgen::globe::PlanetBiomes& planet;
	};
	BiomeRegions biomeRegions(const BiomeRegionsArgs& args);

	// Whether there would be any land or none at all is the same to it: a sea, lake, or wetland has a share of the window.
	bool hasBiomeWater(const BiomeRegionsArgs& args);

} // namespace world::globe
