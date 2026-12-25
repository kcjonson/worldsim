#pragma once

#include "GroundAmounts.h"
#include "GroundMesh.h"
#include "MeshWindow.h"

namespace world::globe {

	// A patch narrower than the points are apart is a speck, and one that ends in a single point a thorn. A point with fewer
	// than two of its own ground beside it takes the next ground, and one with nothing else beside it goes far enough from the
	// next that the waves along the edges (GroundWobble) don't bring that up. What becomes of a point goes by those up to two
	// steps from it, so on the window's outer two rings it means nothing.
	void dropSpecks(GroundCover& cover, const GroundMesh& mesh, const MeshWindow& window);

} // namespace world::globe
