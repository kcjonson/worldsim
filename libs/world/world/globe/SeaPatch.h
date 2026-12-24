#pragma once

#include "GroundMesh.h"
#include "MeshWindow.h"

#include <globe/WaterOutline.h>

#include <vector>

namespace world::globe {

	// The sea in a window, as water for geometry::globe::waterOutline: its shores, and the window's own edge where the sea
	// goes on over it. `meters` is how far into the sea each point is. The patch has no loops when there is no sea.
	geometry::globe::GroundPatch seaPatch(const GroundMesh& mesh, const MeshWindow& window, const std::vector<float>& meters);

} // namespace world::globe
