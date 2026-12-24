#pragma once

#include <globe/Place.h>
#include <world/rendering/globe/GroundCamera.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>

namespace world_sim::walk {

	// The game's camera (world/camera/WorldCamera.h) on a globe: the same zoom levels, speed, and easing.
	class WalkCamera {
	  public:
		static constexpr double kPixelsPerMeter = 8.0; // at zoom 1, as the game's scene has it

		// Jump, with no easing.
		void lookAt(const glm::dvec3& direction);

		// `way` is no longer than 1, x east and y south. Stops just short of a pole, where there is no way on that is north.
		void move(const glm::dvec2& way, double seconds, double radiusMeters);
		void update(double seconds, double radiusMeters);

		void  zoomIn();
		void  zoomOut();
		void  setZoom(float level);
		float zoom() const { return level; }

		const glm::dvec3&			   direction() const { return middle; }
		worldview::globe::GroundCamera ground(double radiusMeters, const glm::dvec2& viewport) const;

	  private:
		glm::dvec3	middle{1.0, 0.0, 0.0};
		glm::dvec3	target{1.0, 0.0, 0.0};
		std::size_t levelIndex = 6;
		float		level = 3.0F;
	};

} // namespace world_sim::walk
