#pragma once

// MockWorldSampler - Simple noise-based world sampler for development.
// Uses value noise to generate biome regions for testing chunk rendering.
// Will be replaced by SphericalWorldSampler for the real game.

#include "world/chunk/IWorldSampler.h"

#include <cmath>
#include <cstdint>

namespace world {

/// Mock world sampler using value noise for biome generation.
/// Creates a simple but varied world for testing chunk rendering and streaming.
class MockWorldSampler : public IWorldSampler {
  public:
	/// Create a mock world with the given seed, laid on the test's active grid
	explicit MockWorldSampler(uint64_t seed) : IWorldSampler(WorldGrid::active()), m_seed(seed) {}

	/// Sample biome and elevation data for a chunk
	[[nodiscard]] ChunkSampleResult sampleChunk(ChunkCoordinate coord) const override;

	/// Get the world seed
	[[nodiscard]] uint64_t getWorldSeed() const override { return m_seed; }

	/// Elevation at a place, meters
	[[nodiscard]] float sampleElevation(ChunkPlace place) const;

  private:
	uint64_t m_seed;

	[[nodiscard]] float elevationAt(float x, float y) const;

	/// Sample biome weights at a world position
	/// Uses spherical tile quantization - positions are mapped to their containing
	/// spherical tile (~5km), and the tile's center determines the biome.
	[[nodiscard]] BiomeWeights sampleBiomeAt(ChunkPlace place) const;

	/// Get the definitive biome for a spherical tile
	/// Each spherical tile has exactly one biome (per spec)
	[[nodiscard]] Biome getSphericalTileBiome(int32_t tileX, int32_t tileY) const;

	/// Calculate distance from position to nearest spherical tile boundary
	[[nodiscard]] float distanceToTileBoundary(float x, float y) const;

	/// Hash function for deterministic noise
	[[nodiscard]] static uint32_t hash(int32_t x, int32_t y, uint64_t seed);

	/// Value noise in range [0, 1]
	[[nodiscard]] float valueNoise(float x, float y, uint64_t seed) const;

	/// Fractal noise (multiple octaves) in range [0, 1]
	[[nodiscard]] float fractalNoise(float x, float y, uint64_t seed, int octaves, float persistence) const;

	/// Smoothstep interpolation
	[[nodiscard]] static float smoothstep(float t);
};

}  // namespace world
