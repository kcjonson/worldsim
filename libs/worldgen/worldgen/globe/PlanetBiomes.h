#pragma once

#include "worldgen/data/Biome.h"
#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/grid/SphereGrid.h"

#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <span>

// The biomes a generated planet has at a place, straight from its tiles on the globe, with no sheet between
// (docs/technical/world-coordinates.md sections 2.3 and 3).

namespace worldgen {

	// How far to each side of the line between two tiles their biomes blend (3d-to-2d-sampling.md).
	inline constexpr float kBiomeBlendMeters = 500.0F;

} // namespace worldgen

namespace worldgen::globe {

	struct BiomeShare {
		Biome biome = Biome::Ocean;
		float share = 0.0F;
	};

	// Each biome once, never more than a tile and its neighbours have. They add up to 1.
	class BiomeShares {
	  public:
		void						add(Biome biome, float share);
		void						scale(float factor);
		std::span<const BiomeShare> all() const { return {shares.data(), count}; }
		float						of(Biome biome) const;

	  private:
		std::array<BiomeShare, 7> shares{};
		std::size_t				  count = 0;
	};

	class PlanetBiomes {
	  public:
		explicit PlanetBiomes(std::shared_ptr<const GeneratedWorld> world);

		// Continuous everywhere, where three tiles meet too. `direction` is a unit vector from the planet's centre.
		BiomeShares at(const glm::dvec3& direction) const;

		// Water, but for the wetlands, is what the tile's flags and height say, whatever its biome.
		Biome biomeOf(TileId tile) const;

		const GeneratedWorld& world() const { return *planet; }

	  private:
		std::shared_ptr<const GeneratedWorld> planet;
		double								  blendsPerTile = 0.0;
	};

} // namespace worldgen::globe
