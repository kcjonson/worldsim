#pragma once

// How the ground stands turned on the screen (docs/technical/world-coordinates.md 7 and 9.4). North is up at the middle
// of the view. A chunk and a building lie flat along axes of their own, so away from the middle each stands turned by
// a little of its own, which changes slowly as the view pans. footing() is the one call that says how a thing stands and
// where every point of it is: a building (GroundPieces) as one rigid piece about its point nearest the middle, whatever
// stands beside it. Every drawer, outline, preview, and click comes to it. Today's map is flat, so every place has the
// view's turn.
//
// What is drawn for one direction of the screen (a wall's faces, a floor's step, an item's view) is laid for a turn and
// drawn turned by what the place has turned since, until redrawDue says to lay it again.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <glm/vec2.hpp>

#include <cmath>
#include <functional>
#include <utility>

namespace world {

	/// How far a thing may turn, in degrees, from the turn it was laid for before it is laid again.
	inline constexpr double kRedrawTurnDegrees = 0.5;

	/// A turn of the ground on the screen, clockwise: from ground metres (x east, y south) to view metres (x right, y down
	/// the screen) and back.
	struct ViewTurn {
		double cosine = 1.0;
		double sine = 0.0;

		ViewTurn() = default;
		bool operator==(const ViewTurn&) const = default;
		explicit ViewTurn(double radians) : cosine(std::cos(radians)), sine(std::sin(radians)) {}

		template <typename Number>
		[[nodiscard]] glm::vec<2, Number> toView(glm::vec<2, Number> ground) const {
			const auto across = static_cast<Number>(cosine);
			const auto along = static_cast<Number>(sine);
			return {ground.x * across - ground.y * along, ground.y * across + ground.x * along};
		}

		template <typename Number>
		[[nodiscard]] glm::vec<2, Number> toGround(glm::vec<2, Number> view) const {
			const auto across = static_cast<Number>(cosine);
			const auto along = static_cast<Number>(sine);
			return {view.x * across + view.y * along, view.y * across - view.x * along};
		}
	};

	/// What stands on the ground as one rigid piece: the box round it along its own axes, from its north-west corner.
	struct GroundPiece {
		WorldPoint low;
		glm::dvec2 size{0.0};
	};

	/// Which piece a place is part of; null for open ground. Asked on the main thread, many times a frame.
	class GroundPieces {
	  public:
		virtual ~GroundPieces() = default;
		[[nodiscard]] virtual const GroundPiece* at(WorldPoint place) const = 0;
	};

	/// How a rigid thing stands in the view: turned by `turn` about `pivot`, which is `pivotMeters` from the middle of the
	/// view along the screen's axes.
	struct Footing {
		double	   turn = 0.0;
		ViewTurn   axes;
		WorldPoint pivot;
		glm::dvec2 pivotMeters{0.0};

		/// A point of the thing, in metres from the middle of the view along the screen's axes, and back.
		[[nodiscard]] glm::dvec2 meters(WorldPoint point) const { return pivotMeters + axes.toView(offsetExact(pivot, point)); }
		[[nodiscard]] WorldPoint place(glm::dvec2 fromMiddle) const { return pivot + axes.toGround(fromMiddle - pivotMeters); }
	};

	class GroundTurn {
	  public:
		GroundTurn() = default;
		explicit GroundTurn(double radians);

		/// The view's own turn, in radians clockwise, within half a turn.
		[[nodiscard]] double view() const { return viewRadians; }
		void				 setView(double radians);

		/// The place in the middle of the view, and the screen pixels a metre: WorldCamera keeps both.
		void setMiddle(WorldPoint place) { middle = place; }
		void setScale(double pixels) { pixelsPerMeter = pixels; }

		/// The buildings, each of which stands as one; not owned.
		void setPieces(const GroundPieces* buildings) { pieces = buildings; }

		/// Whether every place has the view's turn.
		[[nodiscard]] bool flat() const { return !ownTurn; }

		/// How what stands at `place` does: its building, with what is on it, or a thing on open ground, about its place. A
		/// building whose turn would move no corner of it by a pixel has none, so its level and upright edges stay on whole
		/// pixels; over the next pixel the turn comes in, so nothing jumps.
		[[nodiscard]] Footing footing(WorldPoint place) const;
		/// How a chunk's ground does, about its point nearest the middle: two that meet part by next to nothing there.
		[[nodiscard]] Footing footing(ChunkCoordinate chunk) const;

		/// The turn alone.
		[[nodiscard]] double at(WorldPoint place) const { return ownTurn ? footing(place).turn : viewRadians; }
		[[nodiscard]] double of(ChunkCoordinate chunk) const { return ownTurn ? footing(chunk).turn : viewRadians; }

		/// Gives each place a turn past the view's own, in radians: the dev tools and tests, on a map that has none.
		void setOwnTurns(std::function<double(WorldPoint)> past) { ownTurn = std::move(past); }

		/// Metres along the screen's axes from `from` to `to`, each where its footing has it.
		[[nodiscard]] glm::vec2	 meters(WorldPoint from, WorldPoint to) const;
		/// The place `meters` from `from` along the screen's axes.
		[[nodiscard]] WorldPoint place(WorldPoint from, glm::dvec2 meters) const;
		/// The place that far from the middle of the view.
		[[nodiscard]] WorldPoint placeFromMiddle(glm::dvec2 meters) const;

		/// kRedrawTurnDegrees, unless the dev tools have set another.
		void				 setRedrawTurn(double degrees) { redrawDegrees = degrees; }
		[[nodiscard]] double redrawTurn() const { return redrawDegrees; }

		/// The turn to lay a thing for that stands turned by `turn`: the whole redraw steps in it, so one turned by less
		/// than a step is laid square; to a hundredth of a degree, an item's own step (assets::kTurnQuantaPerTurn).
		[[nodiscard]] double laidFor(double turn) const;
		/// Whether a thing laid for `laid` that stands turned by `turn` is to be laid again: past the step, or back square.
		[[nodiscard]] bool redrawDue(double turn, double laid) const;

	  private:
		[[nodiscard]] glm::dvec2 fromMiddle(WorldPoint place) const;
		[[nodiscard]] WorldPoint nearestToMiddle(WorldPoint low, glm::dvec2 size) const;

		double							  viewRadians = 0.0;
		ViewTurn						  axes; // viewRadians, as its cosine and sine
		WorldPoint						  middle;
		double							  pixelsPerMeter = 1.0;
		const GroundPieces*				  pieces = nullptr;
		std::function<double(WorldPoint)> ownTurn;
		double							  redrawDegrees = kRedrawTurnDegrees;
	};

	/// The way from the turn `from` to the turn `to`, in radians, within half a turn.
	[[nodiscard]] double turnPast(double from, double to);

} // namespace world
