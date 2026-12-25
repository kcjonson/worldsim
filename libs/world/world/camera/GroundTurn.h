#pragma once

// How the ground stands on the screen (docs/technical/world-coordinates.md 7 and 9.4). The view is the flat ground at the
// place in its middle, north up. A chunk and a building lie flat along axes of their own, so away from the middle each stands
// turned by a little of its own, which changes slowly as the view pans. footing() is the one call that says how a thing stands
// and where every point of it is: a building (GroundPieces) as one rigid piece about its point nearest the middle, whatever
// stands beside it. Every drawer, outline, preview, and click comes to it.
//
// What is drawn for one direction of the screen (a wall's faces, a floor's step, an item's view) is laid for a turn and
// drawn turned by what the place has turned since, until redrawDue says to lay it again.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldPoint.h"

#include <glm/vec2.hpp>

#include <cmath>

namespace world {

	// How far a thing may turn, in degrees, from the turn it was laid for before it is laid again.
	inline constexpr double kRedrawTurnDegrees = 0.5;

	// A turn of the ground on the screen, clockwise: from ground metres (x east, y south) to view metres (x right, y down
	// the screen) and back.
	struct ViewTurn {
		double cosine = 1.0;
		double sine = 0.0;

		ViewTurn() = default;
		bool operator==(const ViewTurn&) const = default;
		explicit ViewTurn(double radians)
			: cosine(std::cos(radians)),
			  sine(std::sin(radians)) {}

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

	// What stands on the ground as one rigid piece: the frame its own numbers are in, and the box round it there, in metres.
	struct GroundPiece {
		Frame	   frame;
		glm::dvec2 low{0.0};
		glm::dvec2 size{0.0};
	};

	// Which piece a place is part of; null for open ground. Asked on the main thread, many times a frame.
	class GroundPieces {
	  public:
		virtual ~GroundPieces() = default;
		[[nodiscard]] virtual const GroundPiece* at(WorldPoint place) const = 0;
	};

	// How a rigid thing stands in the view: the metres of `frame` turned by `turn` about `pivotInFrame`, which is `pivotMeters`
	// from the middle of the view along the screen's axes.
	struct Footing {
		double	   turn = 0.0;
		ViewTurn   axes;
		Frame	   frame;
		glm::dvec2 pivotMeters{0.0};
		glm::dvec2 pivotInFrame{0.0};

		// A point of the thing, in metres from the middle of the view along the screen's axes, and back.
		[[nodiscard]] glm::dvec2 meters(WorldPoint point) const { return pivotMeters + axes.toView(frame.metersExact(point) - pivotInFrame); }
		[[nodiscard]] WorldPoint place(glm::dvec2 fromMiddle) const { return frame.point(pivotInFrame + axes.toGround(fromMiddle - pivotMeters)); }
	};

	class GroundTurn {
	  public:
		// The place in the middle of the view, and the screen pixels a metre: WorldCamera keeps both.
		void setMiddle(WorldPoint place) { view = Frame::at(place); }
		void setScale(double pixels) { pixelsPerMeter = pixels; }

		// The buildings, each of which stands as one; not owned.
		void setPieces(const GroundPieces* buildings) { pieces = buildings; }

		// How what stands at `place` does: its building, with what is on it, or a thing on open ground, about its place. A
		// building whose turn would move no corner of it by a pixel has none, so its level and upright edges stay on whole
		// pixels; over the next pixel the turn comes in, so nothing jumps.
		[[nodiscard]] Footing footing(WorldPoint place) const;
		// How a chunk does, by its own frame.
		[[nodiscard]] Footing footing(ChunkCoordinate chunk) const { return standing(Frame(chunk)); }
		// How flat ground does that is measured in a frame of its own.
		[[nodiscard]] Footing footing(const Frame& frame) const { return standing(frame); }

		// The turn alone.
		[[nodiscard]] double at(WorldPoint place) const { return footing(place).turn; }
		[[nodiscard]] double of(ChunkCoordinate chunk) const { return footing(chunk).turn; }

		// Metres along the screen's axes from the middle of the view, where the place's footing has it, and back.
		[[nodiscard]] glm::dvec2 fromMiddle(WorldPoint place) const;
		[[nodiscard]] WorldPoint placeFromMiddle(glm::dvec2 meters) const;
		// The same from one place to another.
		[[nodiscard]] glm::vec2	 meters(WorldPoint from, WorldPoint to) const { return glm::vec2(fromMiddle(to) - fromMiddle(from)); }
		[[nodiscard]] WorldPoint place(WorldPoint from, glm::dvec2 meters) const { return placeFromMiddle(fromMiddle(from) + meters); }

		// kRedrawTurnDegrees, unless the dev tools have set another.
		void				 setRedrawTurn(double degrees) { redrawDegrees = degrees; }
		[[nodiscard]] double redrawTurn() const { return redrawDegrees; }

		// The turn to lay a thing for that stands turned by `turn`: the whole redraw steps in it, so one turned by less
		// than a step is laid square; to a hundredth of a degree, an item's own step (assets::kTurnQuantaPerTurn).
		[[nodiscard]] double laidFor(double turn) const;
		// Whether a thing laid for `laid` that stands turned by `turn` is to be laid again: past the step, or back square.
		[[nodiscard]] bool redrawDue(double turn, double laid) const;

	  private:
		[[nodiscard]] const GroundPiece* pieceAt(WorldPoint place) const { return pieces != nullptr ? pieces->at(place) : nullptr; }
		[[nodiscard]] Footing			 standing(const Frame& frame) const;
		[[nodiscard]] Footing			 standing(const GroundPiece& piece) const;

		Frame				view; // at the middle
		double				pixelsPerMeter = 1.0;
		const GroundPieces* pieces = nullptr;
		double				redrawDegrees = kRedrawTurnDegrees;
	};

	// The way from the turn `from` to the turn `to`, in radians, within half a turn.
	[[nodiscard]] double turnPast(double from, double to);

} // namespace world
