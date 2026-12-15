#pragma once

// GeneratedWorldSampler - IWorldSampler backed by a 3D generated planet.
// Samples biomes and elevations around a landing site via worldgen::PlanetSampler;
// elevations are meters above sea level (the PlanetSampler unit contract).

#include "world/chunk/IWorldSampler.h"

#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/sampling/PlanetSampler.h>
#include <worldgen/sampling/PondNetwork2D.h>
#include <worldgen/sampling/RiverNetwork2D.h>

#include <cstdint>
#include <memory>
#include <optional>

namespace world {

class GeneratedWorldSampler : public IWorldSampler {
  public:
	/// The landing places the landing-laid sheet; a sheet that wraps is the planet's own and ignores it.
	GeneratedWorldSampler(std::shared_ptr<const worldgen::GeneratedWorld> world,
	                      double landingLatDeg, double landingLonDeg, WorldGrid sheet = WorldGrid::landingLaid());

	/// Sample biome and elevation data for a chunk from the generated planet
	[[nodiscard]] ChunkSampleResult sampleChunk(ChunkCoordinate coord) const override;

	/// Get the world seed (GeneratedWorld::params.seed)
	[[nodiscard]] uint64_t getWorldSeed() const override { return sampler.seed(); }

  private:
	/// Elevation, metres above sea level, and biome weights at a place.
	[[nodiscard]] float		   sampleElevation(const ChunkPlace& place) const;
	[[nodiscard]] BiomeWeights sampleBiomeAt(const ChunkPlace& place) const;

	worldgen::PlanetSampler sampler;
	// Present only when the world carries drainage data (FlowAccum + Downhill).
	// Worlds saved before the hydrology epic lack it; rivers are then absent.
	std::optional<worldgen::RiverNetwork2D> riverNetwork;
	// Present only when the world also carries precipitation + biome (the pond
	// weighting needs them); older saves degrade to no ponds.
	std::optional<worldgen::PondNetwork2D> pondNetwork;
};

}  // namespace world
