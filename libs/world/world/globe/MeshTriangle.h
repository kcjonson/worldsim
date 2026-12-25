#pragma once

#include "GroundMesh.h"

#include <array>

namespace world::globe {

	// The mesh's triangle that a spot of ground is in, and how much of the spot each of its points is. The weights add up to 1.
	struct MeshTriangle {
		std::array<MeshPoint, 3> points;
		std::array<double, 3>	 weights{};
	};

	// `direction` from the planet's centre, of any length but zero. The ground's shader does the same (globe_land.glsl).
	MeshTriangle meshTriangleAt(const GroundMesh& mesh, const glm::dvec3& direction);

	// The one of its points that the spot is nearest.
	MeshPoint nearestMeshPoint(const GroundMesh& mesh, const glm::dvec3& direction);

} // namespace world::globe
