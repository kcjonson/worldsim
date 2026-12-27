#pragma once

#include <construction/ConstructionWorld.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <array>
#include <optional>

namespace ecs {

/// A built door's footprint through its wall, as a rectangle round the middle of its own frame.
struct Doorway {
	world::PointRing corners; // four
	world::Frame	 frame;
	glm::dvec2		 along{1.0, 0.0};
	glm::dvec2		 across{0.0, 1.0};
	glm::dvec2		 halfMeters{0.0};

	/// None for an opening that is no built door.
	[[nodiscard]] static std::optional<Doorway> of(const construction::ConstructionWorld& constructionWorld, const construction::Opening& opening);

	/// Whether any part of the body is in it.
	[[nodiscard]] bool holdsPartOf(const world::WorldPoint& body, double radiusMeters) const;
	/// The nearest place on each side of the wall, the nearer first, where the body is out of it by `marginMeters`.
	[[nodiscard]] std::array<world::WorldPoint, 2> placesBeside(const world::WorldPoint& body, double radiusMeters, double marginMeters) const;
	/// The shares of the way from `from` to `to` at which it enters and leaves the doorway.
	struct Span {
		double enters = 0.0;
		double leaves = 0.0;
	};
	[[nodiscard]] std::optional<Span> spanOf(const world::WorldPoint& from, const world::WorldPoint& to) const;
};

} // namespace ecs
