#pragma once

#include <globe/Place.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <span>

namespace worldgen::globe {

	// The ground within a distance of a spot. It is the same round a pole as anywhere.
	struct GroundArea {
		glm::dvec3 middle{0.0}; // a unit vector from the planet's centre
		double	   reachMeters = 0.0;
	};

	inline glm::dvec3 unitToward(const geometry::globe::Place& place) {
		return glm::normalize(glm::dvec3(directionOf(place)));
	}

	// Everything within `marginMeters` of an outline and of what it encloses, by a spot in the middle of it: for a chunk, its
	// frame's origin and its border. Not for an outline that goes a quarter of the way round the planet.
	inline GroundArea areaRound(
		const geometry::globe::Planet&			planet,
		const geometry::globe::Place&			middle,
		std::span<const geometry::globe::Place> outline,
		double									marginMeters
	) {
		GroundArea out{.middle = unitToward(middle)};
		for (const geometry::globe::Place& place : outline) {
			out.reachMeters = std::max(out.reachMeters, geometry::globe::groundDistanceMeters(planet, middle, place));
		}
		out.reachMeters += marginMeters;
		return out;
	}

} // namespace worldgen::globe
