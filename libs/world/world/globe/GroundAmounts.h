#pragma once

#include "BiomeContest.h"
#include "GroundMesh.h"
#include "MeshWindow.h"

#include "world/chunk/Chunk.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// How much of each ground is where (docs/technical/world-coordinates.md section 2.3).

namespace world::globe {

	// From the lowest to the highest, as SurfaceField.h stacks them.
	inline constexpr std::array<Surface, 9> kGroundSurfaces = {
		Surface::Mud,
		Surface::Sand,
		Surface::Dirt,
		Surface::GrassShort,
		Surface::Grass,
		Surface::GrassMeadow,
		Surface::GrassTall,
		Surface::Rock,
		Surface::Snow,
	};

	// How far an amount tells the distance. Past it, all are the same.
	inline constexpr float kAmountMeters = 4.0F;

	// An amount from 128 up: this ground is here, and goes on for so many metres. Up to 127: it is so many metres away. At
	// every point one ground is here, and what it has and what the nearest other has add up to 255.
	std::uint8_t	amountOf(float metersPastEdge, bool here);
	constexpr float metersOf(std::uint8_t amount) {
		return (static_cast<float>(amount) - 127.5F) * (kAmountMeters / 127.5F);
	}

	// The grounds at the points of a window, those on its outer three rings apart.
	struct GroundCover {
		std::vector<std::uint8_t> amounts; // kGroundSurfaces.size() for each point, in that order
		std::vector<std::uint8_t> here;	   // the number in kGroundSurfaces of the one that is here
		std::vector<float>		  toEdge;  // metres to where it ends, no more than kAmountMeters
		std::int64_t			  noiseSamples = 0;
	};

	struct GroundCoverArgs {
		const GroundMesh&		  mesh;
		const MeshWindow&		  window;
		const BiomeRegions&		  biomes; // of the same window
		const std::vector<float>& depth;  // metres into any water at each point, empty for none near
		std::uint64_t			  worldSeed = 0;
	};
	GroundCover groundCover(const GroundCoverArgs& args);

} // namespace world::globe
