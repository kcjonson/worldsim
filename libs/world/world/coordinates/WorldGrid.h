#pragma once

// The planet, and the one way to get from a chunk or a point to the chunks and cells around it
// (docs/technical/world-coordinates.md sections 2 and 3).

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldCell.h"
#include "world/coordinates/WorldPoint.h"

#include <globe/Frame.h>
#include <globe/Place.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace world::globe {
	class ChunkBorders;
	class GroundChunks;
} // namespace world::globe

namespace world {

	// One of the pieces a chunk is cut into (WorldGrid::pieces).
	class ChunkPiece {
	  public:
		// The place a share of the way across the piece, west to east, and down it, north to south, each 0 to 1.
		WorldPoint at(double across, double down) const;
		// The place `metersAway` east and south of that one, or by the edge of the chunk where that is past it.
		WorldPoint inChunkBy(double across, double down, glm::dvec2 metersAway) const;
		WorldPoint middle() const { return at(0.5, 0.5); }
		double	   squareMeters() const { return areaMeters; }

	  private:
		friend class WorldGrid;

		// Radians, north from the equator and east from longitude 0.
		struct Box {
			double south = 0.0;
			double north = 0.0;
			double west = 0.0;
			double east = 0.0;
		};

		Box			  box;
		Box			  chunkBox;
		double		  areaMeters = 0.0;
	};

	// A box laid from a place in the frame there, as a chunk's frame sees it. The two are turned from each other.
	struct BoxInChunk {
		glm::dvec2 corner{0.0}; // the place it is laid from
		glm::dvec2 east{1.0, 0.0};
		glm::dvec2 south{0.0, 1.0};
		glm::vec2  size{0.0F};

		// The box along the chunk's axes that holds it.
		glm::dvec2 low{0.0};
		glm::dvec2 high{0.0};

		// Whether a spot of the chunk is in the box, edges included.
		bool holds(glm::dvec2 metersFromMiddle) const {
			const glm::dvec2 gap = metersFromMiddle - corner;
			const glm::vec2	 at(glm::dot(gap, east), glm::dot(gap, south));
			return at.x >= 0.0F && at.x <= size.x && at.y >= 0.0F && at.y <= size.y;
		}
	};

	class WorldGrid {
	  public:
		// Refuses a radius outside 0.1 to 10 Earth radii.
		static std::optional<WorldGrid> planet(double radiusMeters);

		// Installs a grid as the active one for its lifetime, over any grid already active, which is active again when it ends.
		// Scopes end in the reverse order they began. The active grid is a plain pointer: install it before, and keep it past,
		// every thread that reads points.
		class Scope;

		static const WorldGrid& active();
		static bool				hasActive();

		bool operator==(const WorldGrid& other) const { return ground == other.ground; }

		const geometry::globe::Planet& planet() const { return ground; }
		const globe::GroundChunks&	   chunks() const;
		globe::ChunkBorders&		   borders() const; // for any thread

		bool contains(ChunkCoordinate chunk) const;
		// The chunk of a band and a number in it, absent when the world has none.
		std::optional<ChunkCoordinate> chunkNamed(std::int32_t band, std::int32_t number) const;

		ChunkCoordinate		   chunkAt(const WorldPoint& point) const;
		geometry::globe::Frame chunkFrame(ChunkCoordinate chunk) const; // at its middle
		glm::dvec2			   metersFromMiddle(ChunkCoordinate chunk, const WorldPoint& point) const;

		// Corners round the chunk, close enough to its border to draw or measure for its shape.
		PointRing outline(ChunkCoordinate chunk) const;

		// The chunks that touch `chunk`, at an edge or a corner. How many there are varies.
		std::vector<ChunkCoordinate> neighbors(ChunkCoordinate chunk) const;

		// The chunk cut into pieces about `aboutMeters` on a side, which cover it with none left over and share no ground:
		// strips from the north, each strip's pieces from the west.
		std::vector<ChunkPiece> pieces(ChunkCoordinate chunk, double aboutMeters) const;

		// The box of a size in metres east and south of `low`, laid in the frame at `low`, as `chunk` sees it.
		BoxInChunk boxInChunk(ChunkCoordinate chunk, const WorldPoint& low, glm::vec2 sizeMeters) const;

		// A number for the cell of `cellSize` a place is in, which no other cell of its chunk has.
		std::uint32_t cellInChunk(const WorldPoint& point, CellSize cellSize) const;

		// The chunks a circle reaches, and one now and then that it only nearly does, into `out` (cleared first).
		void						 chunksNear(const WorldPoint& point, float radiusMeters, std::vector<ChunkCoordinate>& out) const;
		std::vector<ChunkCoordinate> chunksCovering(const PointRing& ring) const;
		// Those a box touches: a low corner, and a size in metres east and south in the frame there.
		std::vector<ChunkCoordinate> chunksCovering(const WorldPoint& low, glm::dvec2 sizeMeters) const;

		WorldCell cell(const WorldPoint& point, CellSize cellSize) const;
		// A place by the middle of a cell of `cellSize`, and how far from it a place in the cell can be.
		WorldPoint				cellCenter(WorldCell cell, CellSize cellSize) const;
		static constexpr double metersFromCellCenter(CellSize cellSize) {
			constexpr double kHalfDiagonal = 0.8660254037844387; // of a cube of side 1, rounded up
			return cellSize.meters() * kHalfDiagonal + 0.001;
		}
		// A distance no place in the cell is nearer to `point` than, 0 for the cell the point is in.
		float metersToCell(const WorldPoint& point, WorldCell cell, CellSize cellSize) const;
		// The widest radius cellsNear and chunksNear take.
		double widestSearchMeters() const { return radius / 8.0; }
		// The cells of `cellSize` a circle reaches, and a few that it only nearly does, into `out` (cleared first).
		void cellsNear(const WorldPoint& point, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out) const;
		// Those of them that a narrower circle doesn't reach.
		void cellsBetween(
			const WorldPoint& point, float narrowerMeters, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out
		) const;
		// The cells a box touches, and a few round it. The box is laid as chunksCovering's.
		std::vector<WorldCell> cellsCovering(const WorldPoint& low, glm::dvec2 sizeMeters, CellSize cellSize) const;

	  private:
		struct Chunks;
		explicit WorldGrid(const geometry::globe::Planet& planet);

		glm::dvec3 spotMeters(const WorldPoint& point) const;
		// Calls `visit` with the cells the ground runs through within the radius, but for those a narrower circle reaches.
		template <typename Visit>
		void eachCellNear(const WorldPoint& point, double narrowerMeters, double reachMeters, CellSize cellSize, const Visit& visit) const;

		geometry::globe::Planet ground;
		double					radius; // in metres
		std::shared_ptr<Chunks> shared;
	};

	class WorldGrid::Scope {
	  public:
		explicit Scope(const WorldGrid& grid);
		~Scope();
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
		Scope(Scope&&) = delete;
		Scope& operator=(Scope&&) = delete;

	  private:
		const WorldGrid		   installed;
		const WorldGrid* const previous;
	};

} // namespace world
