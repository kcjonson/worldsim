#pragma once

// The rules any polygon a player draws has, whatever it is of. Each says only where the outline breaks it; the caller
// has the words, the order the rules are asked in, and what else its own kind of area must meet (a foundation's:
// ConstructionValidator). Points are whole millimetres of one world::Frame, and least distances allow for rounding
// (LeastDistance.h).

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

namespace construction {

	struct OutlineLimits {
		int			 maxPoints = 0;
		std::int64_t leastPointDistanceMm = 0;
		double		 leastAreaSquareMeters = 0.0;
	};

	/// Two points, or the two edges starting at them, by their place in the ring.
	struct OutlinePair {
		std::size_t first = 0;
		std::size_t second = 0;
	};

	/// Whether the run from `from` to `to` is shorter than `leastMm` as drawn.
	[[nodiscard]] bool shorterThan(const geometry::Vec2i64& from, const geometry::Vec2i64& to, std::int64_t leastMm);

	[[nodiscard]] bool hasTooManyPoints(const geometry::Ring& points, const OutlineLimits& limits);

	/// The first two neighbouring points nearer than the least distance that `excused` (when given) doesn't let pass.
	/// `closed` takes in the last and the first.
	using ExcusedPair = std::function<bool(const geometry::Vec2i64& first, const geometry::Vec2i64& second)>;
	[[nodiscard]] std::optional<OutlinePair>
	pointsTooClose(const geometry::Ring& points, bool closed, const OutlineLimits& limits, const ExcusedPair& excused = {});

	/// The first two edges, not neighbours, that cross or touch. `closed` takes in the edge back to the first point.
	[[nodiscard]] std::optional<OutlinePair> edgesMeeting(const geometry::Ring& points, bool closed);

	/// The first corner of a closed ring within `withinMm` of an edge it is no end of, and that edge. Two outlines whose
	/// corners each stray by under half as much still have their edges on the same sides of each other.
	[[nodiscard]] std::optional<OutlinePair> cornerNearEdge(const geometry::Ring& ring, std::int64_t withinMm);

	/// Whether an area is under the least, allowing for the rounding of the points all round its edges.
	[[nodiscard]] bool isAreaTooSmall(double areaSquareMeters, double perimeterMeters, const OutlineLimits& limits);

	/// The first point where nothing is built for being too near a pole (BuildableGround.h).
	[[nodiscard]] std::optional<std::size_t> pointNearPole(const world::Frame& frame, const geometry::Ring& points);

	/// The same of a closed ring's edges, each at its nearest to the pole, for edges too long for their ends to answer.
	[[nodiscard]] bool ringNearPole(const world::Frame& frame, const geometry::Ring& ring);

} // namespace construction
