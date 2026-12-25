#include "GroundTurn.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <numbers>

namespace world {

	namespace {
		constexpr double kDegreesPerRadian = 180.0 / std::numbers::pi;
		constexpr double kQuantumDegrees = 0.01;

		// How much of its turn a building shows whose turn moves its farthest corner by `pixels`.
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

	Footing GroundTurn::standing(const Frame& frame) const {
		const double turn = frame.turnTo(view);
		return {.turn = turn, .axes = ViewTurn(turn), .frame = frame, .pivotMeters = view.metersExact(frame.origin())};
	}

	Footing GroundTurn::standing(const GroundPiece& piece) const {
		const glm::dvec2 high = piece.low + piece.size;
		const WorldPoint pivot = piece.frame.point(glm::clamp(piece.frame.metersExact(view.origin()), piece.low, high));
		// Its turn is the ground's at the pivot. Its own axes may lie a little otherwise there, a long way from where its frame
		// stands, and all of it is measured by them, so that no two parts of it come apart.
		Footing out = standing(Frame::at(pivot));
		out.frame = piece.frame;
		out.pivotInFrame = piece.frame.metersExact(pivot);
		const double shown =
			shownOfTurn(std::abs(out.turn) * glm::length(glm::max(out.pivotInFrame - piece.low, high - out.pivotInFrame)) * pixelsPerMeter);
		if (shown < 1.0) {
			out.turn *= shown;
			out.axes = ViewTurn(out.turn);
		}
		return out;
	}

	Footing GroundTurn::footing(WorldPoint place) const {
		const GroundPiece* const piece = pieceAt(place);
		return piece != nullptr ? standing(*piece) : standing(Frame::at(place));
	}

	glm::dvec2 GroundTurn::fromMiddle(WorldPoint place) const {
		const GroundPiece* const piece = pieceAt(place);
		return piece != nullptr ? standing(*piece).meters(place) : view.metersExact(place);
	}

	WorldPoint GroundTurn::placeFromMiddle(glm::dvec2 meters) const {
		const WorldPoint		 place = view.point(meters);
		const GroundPiece* const piece = pieceAt(place);
		return piece != nullptr ? standing(*piece).place(meters) : place;
	}

	double GroundTurn::laidFor(double turn) const {
		constexpr double kRounding = 1e-6; // of a step: 17 degrees is 34 half degrees, not 33.999
		const double	 degrees = std::remainder(turn, 2.0 * std::numbers::pi) * kDegreesPerRadian;
		const double	 whole =
			redrawDegrees > 0.0 ? std::trunc((degrees + std::copysign(kRounding, degrees)) / redrawDegrees) * redrawDegrees : degrees;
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
