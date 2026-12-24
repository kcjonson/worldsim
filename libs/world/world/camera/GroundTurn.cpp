#include "GroundTurn.h"

#include <numbers>

namespace world {

	namespace {
		constexpr double kDegreesPerRadian = 180.0 / std::numbers::pi;
		constexpr double kQuantumDegrees = 0.01;
	} // namespace

	double turnPast(double from, double to) {
		return std::remainder(to - from, 2.0 * std::numbers::pi);
	}

	GroundTurn::GroundTurn(double radians) {
		setView(radians);
	}

	void GroundTurn::setView(double radians) {
		viewRadians = std::remainder(radians, 2.0 * std::numbers::pi);
		axes = ViewTurn(viewRadians);
	}

	glm::dvec2 GroundTurn::fromCorner(ChunkCoordinate corner, WorldPoint point) const {
		const ChunkCoordinate chunk = point.chunk();
		return axes.toView(offsetExact(WorldPoint(corner, glm::dvec2(0.0)), WorldPoint(chunk, glm::dvec2(0.0)))) +
			   ViewTurn(of(chunk)).toView(point.metersInChunk());
	}

	glm::vec2 GroundTurn::meters(WorldPoint from, WorldPoint to) const {
		if (!ownTurn) {
			return axes.toView(offset(from, to));
		}
		return glm::vec2(fromCorner(from.chunk(), to) - fromCorner(from.chunk(), from));
	}

	WorldPoint GroundTurn::place(WorldPoint from, glm::dvec2 meters) const {
		WorldPoint point = from + axes.toGround(meters);
		if (!ownTurn) {
			return point;
		}
		// Which chunk's axes the place lies along is known once the place is: a couple of tries settle it.
		constexpr int kTries = 4;
		for (int attempt = 0; attempt < kTries; ++attempt) {
			const glm::dvec2 left = meters - (fromCorner(from.chunk(), point) - fromCorner(from.chunk(), from));
			point = point + ViewTurn(of(point.chunk())).toGround(left);
		}
		return point;
	}

	double GroundTurn::laidFor(double turn) const {
		constexpr double kRounding = 1e-6; // of a step: 17 degrees is 34 half degrees, not 33.999
		const double	 degrees = std::remainder(turn, 2.0 * std::numbers::pi) * kDegreesPerRadian;
		const double	 whole = redrawDegrees > 0.0 ? std::trunc((degrees + std::copysign(kRounding, degrees)) / redrawDegrees) * redrawDegrees : degrees;
		return std::round(whole / kQuantumDegrees) * kQuantumDegrees / kDegreesPerRadian;
	}

	bool GroundTurn::redrawDue(double turn, double laid) const {
		if (laid == laidFor(turn)) {
			return false;
		}
		const bool square = std::abs(turnPast(0.0, turn)) * kDegreesPerRadian < kQuantumDegrees;
		return square || std::abs(turnPast(laid, turn)) * kDegreesPerRadian > redrawDegrees;
	}

} // namespace world
