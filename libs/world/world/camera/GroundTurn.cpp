#include "GroundTurn.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <numbers>

namespace world {

	namespace {
		constexpr double kDegreesPerRadian = 180.0 / std::numbers::pi;
		constexpr double kQuantumDegrees = 0.01;

		/// How much of its turn a building shows whose turn moves its farthest corner by `pixels`.
		double shownOfTurn(double pixels) {
			constexpr double kSquarePixels = 1.0; // under this it stands square
			constexpr double kWholePixels = 2.0;  // from this on it shows all of it
			if (pixels <= kSquarePixels) {
				return 0.0;
			}
			return pixels >= kWholePixels ? 1.0 : kWholePixels * (pixels - kSquarePixels) / ((kWholePixels - kSquarePixels) * pixels);
		}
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

	WorldPoint GroundTurn::nearestToMiddle(WorldPoint low, glm::dvec2 size) const {
		return low + glm::clamp(offsetExact(low, middle), glm::dvec2(0.0), size);
	}

	Footing GroundTurn::footing(ChunkCoordinate chunk) const {
		if (!ownTurn) {
			return {.turn = viewRadians, .axes = axes, .pivot = middle};
		}
		constexpr double kInside = 1e-6; // of the far edges, which are the next chunk's
		const WorldPoint pivot = nearestToMiddle(WorldPoint(chunk, glm::dvec2(0.0)), glm::dvec2(static_cast<double>(kChunkWorldSize) - kInside));
		const double	 turn = viewRadians + ownTurn(pivot);
		return {.turn = turn, .axes = ViewTurn(turn), .pivot = pivot, .pivotMeters = axes.toView(offsetExact(middle, pivot))};
	}

	Footing GroundTurn::footing(WorldPoint place) const {
		if (!ownTurn) {
			return {.turn = viewRadians, .axes = axes, .pivot = middle};
		}
		const GroundPiece* const piece = pieces != nullptr ? pieces->at(place) : nullptr;
		const WorldPoint		 pivot = piece != nullptr ? nearestToMiddle(piece->low, piece->size) : place;
		double					 own = ownTurn(pivot);
		if (piece != nullptr) {
			const glm::dvec2 fromLow = offsetExact(piece->low, pivot);
			own *= shownOfTurn(std::abs(own) * glm::length(glm::max(fromLow, piece->size - fromLow)) * pixelsPerMeter);
		}
		const double turn = viewRadians + own;
		return {.turn = turn, .axes = own == 0.0 ? axes : ViewTurn(turn), .pivot = pivot, .pivotMeters = footing(pivot.chunk()).meters(pivot)};
	}

	glm::dvec2 GroundTurn::fromMiddle(WorldPoint place) const {
		return place == middle ? glm::dvec2(0.0) : footing(place).meters(place);
	}

	glm::vec2 GroundTurn::meters(WorldPoint from, WorldPoint to) const {
		if (!ownTurn) {
			return axes.toView(offset(from, to));
		}
		return glm::vec2(fromMiddle(to) - fromMiddle(from));
	}

	WorldPoint GroundTurn::place(WorldPoint from, glm::dvec2 meters) const {
		return ownTurn ? placeFromMiddle(fromMiddle(from) + meters) : from + axes.toGround(meters);
	}

	WorldPoint GroundTurn::placeFromMiddle(glm::dvec2 meters) const {
		WorldPoint point = middle + axes.toGround(meters);
		if (!ownTurn) {
			return point;
		}
		// What the place is part of is known once the place is: a try or two settle it.
		constexpr int	 kTries = 4;
		constexpr double kSettledMeters = 1e-6;
		for (int attempt = 0; attempt < kTries; ++attempt) {
			const WorldPoint was = std::exchange(point, footing(point).place(meters));
			if (distanceMeters(was, point) < kSettledMeters) {
				break;
			}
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
