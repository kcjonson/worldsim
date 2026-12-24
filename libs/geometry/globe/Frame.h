#pragma once

#include "../core/Vec2i64.h"
#include "Place.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

// Flat ground touching the planet at one place (docs/technical/world-coordinates.md section 4), and what is measured
// and moved in it.

namespace geometry::globe {

	// x runs east and y south, as on the screen, so counter-clockwise by the flat tests (a positive cross product) is
	// clockwise seen from above. A place comes in along the line from the planet's centre, so what is straight on the
	// ground is straight here.
	//
	// At a pole, where every way is south or north, the axes are those of a frame a step away along longitude 0.
	class Frame {
	  public:
		Frame(const Planet& planet, const Place& origin);

		const Place& origin() const { return originPlace; }

		// Unit vectors on the planet's axes.
		const glm::dvec3& east() const { return eastAxis; }
		const glm::dvec3& south() const { return southAxis; }
		const glm::dvec3& up() const { return upAxis; }

		// From the origin, in metres. Frames are for near things: the far half of the planet never meets the flat ground,
		// and a place there is infinitely far.
		glm::dvec2 toMeters(const Place& place) const;

		// The same in whole millimetres, for a place that isn't infinitely far. Equal places stay equal, so an outline stays
		// closed. A place and the millimetres it was made from can be 1 mm apart.
		Vec2i64 toMillimeters(const Place& place) const;

		// Gives back the place that toMeters was given.
		Place toPlace(const glm::dvec2& meters) const;

		// A structure's own whole millimetres.
		Place toPlace(const Vec2i64& millimeters) const;

	  private:
		Place toPlaceFromMillimeters(double eastMillimeters, double southMillimeters) const;

		Planet	   planet;
		Place	   originPlace;
		glm::dvec3 eastAxis;
		glm::dvec3 southAxis;
		glm::dvec3 upAxis;
	};

	// The way the shortest line on the ground leaves the frame's origin for `to`: a unit vector, x east and y south. Zero
	// when `to` is the origin. Straight through the planet every way is as short, and it gives one of them.
	glm::dvec2 groundDirection(const Frame& frame, const Place& to);

	// Where a mover is: its place, and what rounding to that left out, in millimetres along the ground on the planet's
	// axes. Without the second a walker's speed would depend on which way it heads.
	struct MoverPosition {
		Place	   place;
		glm::dvec3 remainder{0.0};
	};

	// One step, flat in the frame at the mover's place: x east and y south. One that isn't finite, or is as long as the
	// planet's radius, throws std::invalid_argument.
	MoverPosition moved(const Planet& planet, const MoverPosition& from, const glm::dvec2& stepMeters);

} // namespace geometry::globe
