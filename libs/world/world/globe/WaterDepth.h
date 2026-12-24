#pragma once

#include "GroundMesh.h"
#include "MeshWindow.h"

#include <globe/WaterOutline.h>

#include <span>
#include <vector>

namespace world::globe {

	// How far this reaches from a shore, either way.
	inline constexpr float kWaterDepthReach = 7.5F;

	// Metres from the nearest shore of rivers and ponds at each point of a window, positive in the water, and no further than
	// kWaterDepthReach. Empty without any water. Patches with a line between them in common count as one, so nothing shows
	// where a river was cut into stretches. Each point's answer comes from the patches within reach of it alone.
	std::vector<float> waterDepth(const GroundMesh& mesh, const MeshWindow& window, std::span<const geometry::globe::GroundPatch> water);

} // namespace world::globe
