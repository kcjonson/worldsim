#pragma once

#include "GroundMesh.h"
#include "MeshWindow.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace world::globe {

	// How steep a number is at each point of a window, per metre, from the points round it. On the window's outer ring some
	// are missing, and what stands there means nothing.
	std::vector<float> slopesOf(const GroundMesh& mesh, const MeshWindow& window, const std::vector<float>& values);

	// Adds to some points of a window, marked with a 1, all that their slopes are read from.
	void addSlopePoints(const GroundMesh& mesh, const MeshWindow& window, std::vector<std::uint8_t>& isWanted);

	// Metres from an edge are only told this far.
	inline constexpr float kFarthestFromEdge = 8.0F;

	// From a number whose zeros are an edge. `flattest` is the least slope to believe, or flat ground far from any edge would
	// seem beside one.
	inline float metersFromEdge(float value, float slope, float flattest) {
		return std::clamp(value / std::max(slope, flattest), -kFarthestFromEdge, kFarthestFromEdge);
	}

} // namespace world::globe
