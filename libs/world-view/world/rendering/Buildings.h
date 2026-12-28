#pragma once

// The buildings, as the view turns them (docs/technical/world-coordinates.md 7.1): floors that touch, planned or built,
// and the walls on them are one, which stands in the view as one rigid piece (world::GroundTurn::footing). A wall on no
// floor goes with the walls it meets. A place is a building's when it is on it or within kEdgeMeters of it, so a wall's
// outer face, an outline round it, and an opening's swing are too. The open ground of a courtyard is not.

#include <construction/ConstructionWorld.h>
#include <world/camera/GroundTurn.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <unordered_map>
#include <vector>

namespace worldview {

	class Buildings final : public world::GroundPieces {
	  public:
		static constexpr double kEdgeMeters = 0.5;

		/// Follows the world: the buildings again when its version moved.
		void sync(const construction::ConstructionWorld& world);

		/// The outline being drawn, which is part of the building it touches, else one of its own; empty for none.
		void setPreview(const world::PointRing& outline);

		/// The building at a place, the nearest of two.
		[[nodiscard]] const world::GroundPiece* at(world::WorldPoint place) const override;

		[[nodiscard]] std::size_t count() const { return buildings.size(); }

	  private:
		/// A floor's outline and holes, or a wall's line, measured from `from`.
		struct Shape {
			std::size_t				building = 0;
			world::WorldPoint		from;
			std::vector<glm::dvec2> points; // three or more are closed
			std::vector<std::vector<glm::dvec2>> holes;
			glm::dvec2				low{0.0};
			glm::dvec2				high{0.0};

			/// How far a place is from it, none on it; more than kEdgeMeters may be any number past that.
			[[nodiscard]] double distance(world::WorldPoint place) const;
		};

		[[nodiscard]] static Shape shapeOf(const world::PointRing& points, std::span<const world::PointRing> holes = {});
		/// The shape nearest a place within kEdgeMeters of it; null with none.
		[[nodiscard]] const Shape* nearest(world::WorldPoint place, double& away) const;
		void					   file(std::size_t shape);

		std::vector<world::GroundPiece> buildings;
		std::vector<Shape>				shapes;
		/// By the cells each comes within kEdgeMeters of.
		std::unordered_map<world::WorldCell, std::vector<std::size_t>> shapesNear;

		Shape			   preview; // of no points while nothing is drawn
		world::GroundPiece previewAlone;
		/// A place on the building the preview touches, asked for each time, since the buildings may have changed.
		bool			  previewTouches = false;
		world::WorldPoint previewTouch;
		/// The outline `preview` was made from, and the version of the buildings it was held against.
		world::PointRing previewOutline;
		std::uint64_t	 previewVersion = std::numeric_limits<std::uint64_t>::max();

		std::uint64_t seenVersion = std::numeric_limits<std::uint64_t>::max();
	};

} // namespace worldview
