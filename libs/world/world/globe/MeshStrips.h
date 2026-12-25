#pragma once

#include "GroundMesh.h"
#include "MeshWindow.h"

#include <cstddef>
#include <utility>
#include <vector>

namespace world::globe {

	// The northern row's point that the mesh joins to point `i` of the southern just before the step from it: as many as have
	// stepped already.
	std::int64_t northJoinedTo(std::int64_t south, std::int64_t i, std::int64_t north);

	// The same the other way: the southern row's point joined to point `j` of the northern just before the step from it.
	std::int64_t southJoinedTo(std::int64_t south, std::int64_t j, std::int64_t north);

	// The triangles whose corners a window has, between each of its rows and the next, but for the odd one at either end of a
	// row.
	std::vector<GroundMesh::StripArgs> stripsOf(const MeshWindow& window);

	// The lines round all those triangles, by the numbers of the window's points, counter-clockwise seen from above.
	std::vector<std::pair<std::size_t, std::size_t>> outlineOf(const MeshWindow& window, const std::vector<GroundMesh::StripArgs>& strips);

} // namespace world::globe
