#pragma once

#include <globe/Place.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

// What the ground is looked at from: straight above a spot, north up.

namespace worldview::globe {

	class GroundCamera {
	  public:
		struct Args {
			glm::dvec3 above{0.0, 0.0, 1.0}; // from the planet's centre, of any length
			double	   radiusMeters = 0.0;
			double	   pixelsPerMeter = 1.0;
			glm::dvec2 viewport{0.0}; // pixels
		};
		explicit GroundCamera(const Args& args);

		// Unit vectors on the planet's axes: the camera's own flat frame. At a pole they are a frame's (globe/Frame.h).
		const glm::dvec3& up() const { return upAxis; }
		const glm::dvec3& east() const { return eastAxis; }
		const glm::dvec3& south() const { return southAxis; }

		double			  radiusMeters() const { return radius; }
		double			  pixelsPerMeter() const { return scale; }
		const glm::dvec2& viewport() const { return size; }

		// Where on the flat ground under the camera a spot is seen, in metres from its middle. Only for spots on this half of
		// the planet.
		glm::dvec2 metersTo(const glm::dvec3& direction) const;

		// The direction to a spot on the flat ground.
		glm::dvec3 directionAt(const glm::dvec2& meters) const;

		// From the middle of the view to its corner.
		double reachMeters() const;

	  private:
		glm::dvec3 upAxis;
		glm::dvec3 eastAxis;
		glm::dvec3 southAxis;
		double	   radius;
		double	   scale;
		glm::dvec2 size;
	};

} // namespace worldview::globe
