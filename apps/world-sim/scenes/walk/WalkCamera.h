#pragma once

#include <globe/Place.h>
#include <world/rendering/globe/GroundCamera.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace world_sim::walk {

	// The game's camera (world/camera/WorldCamera.h) on a globe: the same zoom levels, speed, and easing.
	class WalkCamera {
	  public:
		static constexpr double kPixelsPerMeter = 8.0; // at zoom 1, as the game's scene has it

		// Jump, with no easing.
		void lookAt(const glm::dvec3& direction);

		// How fast it goes, in metres a second, while a key asks for `way`: no longer than 1, x east and y south.
		glm::dvec2 speedFor(const glm::dvec2& way) const;

		// Goes east along its circle of latitude and south along its meridian, so that east is as true a way beside a pole as
		// anywhere and comes back to where it began.
		void move(const glm::dvec2& meters, double radiusMeters);
		// The same, with no easing.
		void shift(const glm::dvec2& meters, double radiusMeters);
		void update(double seconds, double radiusMeters);

		// Stops short of a pole, where the rock is near the edge of a view this many pixels high.
		void keepOffPoles(double radiusMeters, double viewportHeight);

		// To the game's next level from any zoom.
		void  zoomIn();
		void  zoomOut();
		void  setZoom(float level);
		float zoom() const { return level; }

		const glm::dvec3&			   direction() const { return middle; }
		worldview::globe::GroundCamera ground(double radiusMeters, const glm::dvec2& viewport) const;

	  private:
		glm::dvec3 middle{1.0, 0.0, 0.0};
		glm::dvec3 target{1.0, 0.0, 0.0};
		float	   level = 3.0F;
	};

} // namespace world_sim::walk
