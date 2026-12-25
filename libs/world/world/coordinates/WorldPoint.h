#pragma once

// A place on the planet, or nowhere (docs/technical/world-coordinates.md section 3).

#include "world/chunk/ChunkCoordinate.h"

#include <globe/Place.h>

#include <glm/vec2.hpp>

#include <cassert>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace world {

	class WorldPoint {
	  public:
		// Nowhere, until it is given a place: compared and hashed as any other, and never measured.
		WorldPoint() = default;
		WorldPoint(const geometry::globe::Place& place)
			: x(place.x),
			  y(place.y),
			  z(place.z) {}
		// So many metres east and south of a chunk's middle, in the chunk's own frame.
		static WorldPoint fromMiddle(ChunkCoordinate chunk, glm::dvec2 meters = glm::dvec2(0.0));

		bool				   isSomewhere() const { return (x | y | z) != 0; }
		geometry::globe::Place place() const {
			assert(isSomewhere() && "a point that is nowhere was measured");
			return {x, y, z};
		}
		ChunkCoordinate chunk() const;
		glm::dvec2		metersFromMiddle() const; // of its chunk

		bool operator==(const WorldPoint&) const = default;

		// Some fixed order, for sorting and grouping: it says nothing of where the places lie.
		std::strong_ordering operator<=>(const WorldPoint&) const = default;

	  private:
		std::int64_t x = 0;
		std::int64_t y = 0;
		std::int64_t z = 0;
	};

	using PointRing = std::vector<WorldPoint>; // closed

	// East and south in the frame at `from`, for near things: what is on the far half of the planet is infinitely far.
	glm::vec2  offset(const WorldPoint& from, const WorldPoint& to);
	glm::dvec2 offsetExact(const WorldPoint& from, const WorldPoint& to);
	// Along the ground, however far.
	double distanceMeters(const WorldPoint& a, const WorldPoint& b);
	// The way to set off for `to`, however far: a unit vector, east and south, or none where they are one place.
	glm::dvec2 directionTo(const WorldPoint& from, const WorldPoint& to);
	// Rounds to a millimetre. What moves a little at a time keeps the rest (geometry::globe::moved).
	WorldPoint operator+(const WorldPoint& point, glm::vec2 offsetMeters);
	WorldPoint operator+(const WorldPoint& point, glm::dvec2 offsetMeters);
	WorldPoint lerp(const WorldPoint& a, const WorldPoint& b, double t);

} // namespace world

template <>
struct std::hash<world::WorldPoint> {
	std::size_t operator()(const world::WorldPoint& point) const noexcept {
		return point.isSomewhere() ? std::hash<geometry::globe::Place>{}(point.place()) : 0;
	}
};
