#pragma once

// How the ground stands turned on the screen (docs/technical/world-coordinates.md 7 and 9.4). North is up at the middle
// of the view. A chunk and a structure lie flat along axes of their own, so away from the middle each stands turned by
// a little of its own, which changes slowly as the view pans. at() is the one call that answers with it: today's map is
// flat, so every place has the view's turn.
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

	class GroundTurn {
	  public:
		GroundTurn() = default;
		explicit GroundTurn(double radians);

		/// The view's own turn, in radians clockwise, within half a turn.
		[[nodiscard]] double view() const { return viewRadians; }
		void				 setView(double radians);

		/// The turn of what stands on axes of its own at `place`: a structure's or an item's by its own place, a chunk's by
		/// its corner's.
		[[nodiscard]] double at(WorldPoint place) const { return ownTurn ? viewRadians + ownTurn(place) : viewRadians; }
		[[nodiscard]] double of(ChunkCoordinate chunk) const { return at(WorldPoint(chunk, glm::dvec2(0.0))); }

		/// Gives each place a turn past the view's own, in radians: the dev tools and tests, on a map that has none.
		void setOwnTurns(std::function<double(WorldPoint)> past) { ownTurn = std::move(past); }

		/// Metres along the screen's axes from `from` to `to`, each lying on its chunk as the chunk stands.
		[[nodiscard]] glm::vec2	 meters(WorldPoint from, WorldPoint to) const;
		/// The place `meters` from `from` along the screen's axes.
		[[nodiscard]] WorldPoint place(WorldPoint from, glm::dvec2 meters) const;

		/// kRedrawTurnDegrees, unless the dev tools have set another.
		void				 setRedrawTurn(double degrees) { redrawDegrees = degrees; }
		[[nodiscard]] double redrawTurn() const { return redrawDegrees; }

		/// The turn to lay a thing for that stands turned by `turn`: the whole redraw steps in it, so one turned by less
		/// than a step is laid square; to a hundredth of a degree, an item's own step (assets::kTurnQuantaPerTurn).
		[[nodiscard]] double laidFor(double turn) const;
		/// Whether a thing laid for `laid` that stands turned by `turn` is to be laid again: past the step, or back square.
		[[nodiscard]] bool redrawDue(double turn, double laid) const;

	  private:
		[[nodiscard]] glm::dvec2 fromCorner(ChunkCoordinate corner, WorldPoint point) const;

		double							   viewRadians = 0.0;
		ViewTurn						   axes; // viewRadians, as its cosine and sine
		std::function<double(WorldPoint)>  ownTurn;
		double							   redrawDegrees = kRedrawTurnDegrees;
	};

	/// The way from the turn `from` to the turn `to`, in radians, within half a turn.
	[[nodiscard]] double turnPast(double from, double to);

} // namespace world
