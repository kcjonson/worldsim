#pragma once

// The view turns what is east or west of its middle, by the planet alone (world::GroundTurn). A test that wants a thing
// turned stands it near a pole and looks at it from the same distance off the pole, some way round.

#include "DynamicEntityRenderSystem.h"

#include <globe/Place.h>
#include <world/camera/GroundTurn.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/trigonometric.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <numbers>

namespace worldview::test {

	inline constexpr double kDegree = std::numbers::pi / 180.0;

	// A kilometre from the north pole, where a degree is 17 m.
	inline constexpr world::test::TestPlace kTurningPlace{"AKilometreFromTheNorthPole", 89.99101, 77.0};

	// The middle of a view that has what stands at `place` turned by so many degrees, clockwise.
	inline world::WorldPoint middleTurning(const world::WorldPoint& place, double degrees) {
		const glm::dvec3 toward(geometry::globe::directionOf(place.place()));
		const double	 latitude = std::atan2(toward.z, std::hypot(toward.x, toward.y));
		const double	 longitude = std::atan2(toward.y, toward.x);
		const double	 round = std::atan2(std::sin(degrees * kDegree) / std::sin(latitude), std::cos(degrees * kDegree));
		return geometry::globe::placeAtLatitudeLongitude(
			world::WorldGrid::active().planet(), glm::degrees(latitude), glm::degrees(longitude + round)
		);
	}

	inline world::GroundTurn groundRound(const world::WorldPoint& middle) {
		world::GroundTurn ground;
		ground.setMiddle(middle);
		return ground;
	}

	// The records are then in metres from the middle of the chunk that `middle` is in.
	inline void lookAt(DynamicEntityRenderSystem& render, const world::WorldPoint& middle) {
		render.setOrigin(middle.chunk(), groundRound(middle));
	}

} // namespace worldview::test
