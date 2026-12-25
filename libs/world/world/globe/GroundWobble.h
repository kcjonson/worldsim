#pragma once

#include "GlobeLattice.h"
#include "GroundAmounts.h"

#include "world/chunk/SurfaceFieldParams.h"

#include <glm/vec3.hpp>

#include <array>
#include <cstddef>

namespace world::globe {

	// The finest part of an edge between two grounds. A chunk's amounts bring its shape down to a metre or two, and three
	// waves of 2, 1, and 0.5 m do the rest, each ground's edge its own way. This is what globe_land.glsl draws close up, so
	// that what a mover stands on is what is under it on the screen. From further off the shader leaves out the finest.
	class GroundWobble {
	  public:
		// `field` has how far each ground's edge goes: today's, all of which includes what the amounts already have.
		GroundWobble(double radiusMeters, const SurfaceFieldParams& field);

		// How far each ground reaches past what its amounts say, in metres. By number in kGroundSurfaces.
		std::array<float, kGroundSurfaces.size()> at(const glm::dvec3& direction) const;

		// None goes further than this.
		float reachMeters() const { return reach; }

	  private:
		GlobeLattice								  lattice;
		std::array<glm::vec3, kGroundSurfaces.size()> ways;
		float										  reach = 0.0F;
	};

} // namespace world::globe
