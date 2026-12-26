#pragma once

// The one rule for the least distances of building (constraints.xml): what a player draws at exactly the least is
// taken, wherever it stands, and what is short of it by more than the rounding is refused.
//
// How far a point is from where it was drawn:
//   - placed by a tool: 0.71 mm, rounded to a whole millimetre each way in the tool's frame;
//   - standing, and read in another structure's frame: 1.42 mm more, rounded to its place and again to the frame.
// An edge strays no farther than its ends do. So the distance between two points placed in one drawing is off by up to
// 1.42 mm, and between a placed one and a standing one, or between the faces of two walls, whose corners are rounded
// once more, by up to 2.83 mm.
//
// Every check of a least distance allows kLeastDistanceSlackMm, once, and the snapping reads the same numbers. What has
// passed is not measured again as part of a larger outline (ConstructionValidator::checkShape's `stood`): each
// further rounding would take a little more.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace construction {

	inline constexpr std::int64_t kLeastDistanceSlackMm = 3;

	// What a measured distance must come to where `leastMm` is the least that may be drawn.
	[[nodiscard]] constexpr std::int64_t leastMeasuredMm(std::int64_t leastMm) {
		return leastMm - kLeastDistanceSlackMm;
	}

	[[nodiscard]] constexpr double leastMeasuredMeters(double leastMeters) {
		return leastMeters - static_cast<double>(kLeastDistanceSlackMm) / 1000.0;
	}

	// How much tighter than it was drawn a corner between two edges so long may measure, in degrees: each edge turns by
	// what its ends stray across it.
	[[nodiscard]] inline double cornerSlackDegrees(double firstLengthMm, double secondLengthMm) {
		const auto turn = [](double lengthMm) {
			return std::asin(std::min(1.0, static_cast<double>(kLeastDistanceSlackMm) / std::max(lengthMm, 1.0)));
		};
		return (turn(firstLengthMm) + turn(secondLengthMm)) * 180.0 / std::numbers::pi;
	}

	// How far an outline so long round may measure from the area it was drawn with, either way: between two edges at the
	// least distance, each stands half the slack in.
	[[nodiscard]] constexpr double areaSlackSquareMeters(double perimeterMeters) {
		return perimeterMeters * static_cast<double>(kLeastDistanceSlackMm) / 2000.0;
	}

} // namespace construction
