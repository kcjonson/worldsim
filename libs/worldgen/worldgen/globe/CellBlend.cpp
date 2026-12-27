#include "CellBlend.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace worldgen::globe {

	// Flat on the face of the icosahedron, as PlanetBiomes measures.
	std::array<CellShare, 3> cellsAround(const SphereGrid& grid, const glm::dvec3& direction) {
		std::uint32_t rhombus = 0;
		double		  u = 0.0;
		double		  v = 0.0;
		grid.locateRhombusUV({direction.x, direction.y, direction.z}, rhombus, u, v);
		const double across = u * grid.subdivision();
		const double along = v * grid.subdivision();

		// The far edges, where u or v is 1, belong to the last cells inside them.
		const int	 last = static_cast<int>(grid.subdivision()) - 1;
		const int	 west = std::min(static_cast<int>(std::floor(across)), last);
		const int	 south = std::min(static_cast<int>(std::floor(along)), last);
		const double x = across - west;
		const double y = along - south;

		// The square of the chart is two triangles, cut along its short diagonal, which is also where a rhombus folds.
		const CellShare east{.cell = grid.canonicalTile(rhombus, west + 1, south), .share = x + y <= 1.0 ? x : 1.0 - y};
		const CellShare north{.cell = grid.canonicalTile(rhombus, west, south + 1), .share = x + y <= 1.0 ? y : 1.0 - x};
		if (x + y <= 1.0) {
			return {{{.cell = grid.canonicalTile(rhombus, west, south), .share = 1.0 - x - y}, east, north}};
		}
		return {{{.cell = grid.canonicalTile(rhombus, west + 1, south + 1), .share = x + y - 1.0}, east, north}};
	}

} // namespace worldgen::globe
