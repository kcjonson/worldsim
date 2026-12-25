#pragma once

// The sheets a world is laid on, and the one way to get from a chunk or a point to
// the chunks and cells around it. docs/technical/world-coordinates.md sections 2 and 3.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/Lattice.h"
#include "world/coordinates/Sheet.h"
#include "world/coordinates/WorldPoint.h"

#include <worldgen/sampling/SheetMapping.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace world {

	// A square cell size that divides a chunk, so cells line up with chunks and wrap
	// with the sheet. Other sizes are refused here, once, rather than at every lookup.
	class CellSize {
	  public:
		static constexpr std::optional<CellSize> fromMillimeters(std::int64_t millimeters) {
			if (millimeters <= 0 || kChunkMillimeters % millimeters != 0) {
				return std::nullopt;
			}
			return CellSize(millimeters * 1'000'000);
		}

		constexpr std::int64_t nanometers() const { return sizeNanometers; }

	  private:
		explicit constexpr CellSize(std::int64_t newSizeNanometers)
			: sizeNanometers(newSizeNanometers) {}

		std::int64_t sizeNanometers;
	};

	// A cell a place falls in: a name to file things under. What it covers is WorldGrid's to say (cellCenter,
	// metersToCell).
	class WorldCell {
	  public:
		WorldCell() = default;

		// A name no place's cell has, to file something that isn't a place under among cells.
		static WorldCell placeless(std::uint64_t number) { return WorldCell(kPlaceless, static_cast<std::int64_t>(number), 0); }
		// The number it was made with, absent for a place's cell.
		std::optional<std::uint64_t> placelessNumber() const {
			return sheetBits == kPlaceless ? std::optional(static_cast<std::uint64_t>(column)) : std::nullopt;
		}

		bool operator==(const WorldCell&) const = default;
		// Written out because Clang refuses a defaulted one over bit-fields.
		std::strong_ordering operator<=>(const WorldCell& other) const {
			const auto fields = [](const WorldCell& cell) {
				return std::tuple<std::int64_t, std::int64_t, std::int64_t>(cell.column, cell.row, cell.sheetBits);
			};
			return fields(*this) <=> fields(other);
		}

		// A number for random draws, the same for the cell every time. It is no name for the cell: another may have it.
		std::uint64_t drawNumber() const;

	  private:
		friend class WorldGrid;
		friend struct std::hash<WorldCell>;
		friend std::string cellText(WorldCell cell);

		static constexpr std::int64_t kPlaceless = -1;

		WorldCell(std::int64_t onSheet, std::int64_t cellColumn, std::int64_t cellRow)
			: column(cellColumn),
			  row(cellRow),
			  sheetBits(onSheet) {}
		WorldCell(Sheet onSheet, std::int64_t cellColumn, std::int64_t cellRow)
			: WorldCell(static_cast<std::int64_t>(onSheet), cellColumn, cellRow) {}

		Sheet sheet() const { return static_cast<Sheet>(sheetBits); }

	  public:
		// The grid's own numbers for the cell. Sixteen bytes in all: a colonist's memory holds thousands of these.
		std::int64_t column = 0;
		std::int64_t row : 56 = 0;

	  private:
		std::int64_t sheetBits : 8 = 0;
	};
	static_assert(sizeof(WorldCell) == 16);

	// A cell as text, which no other of its size has: a name to put in an id.
	std::string cellText(WorldCell cell);

	// One of the pieces a chunk is cut into (WorldGrid::pieces).
	class ChunkPiece {
	  public:
		// The place a share of the way across the piece, west to east, and down it, north to south, each 0 to 1.
		WorldPoint at(double across, double down) const;
		// The place `metersAway` east and south of that one, or by the edge of the chunk where that is past it.
		WorldPoint inChunkBy(double across, double down, glm::dvec2 metersAway) const;
		WorldPoint middle() const { return at(0.5, 0.5); }
		double	   squareMeters() const { return sizeMeters.x * sizeMeters.y; }

	  private:
		friend class WorldGrid;

		ChunkPiece(WorldPoint northWest, glm::dvec2 pieceMeters)
			: corner(northWest),
			  sizeMeters(pieceMeters) {}

		WorldPoint corner;
		glm::dvec2 sizeMeters;
	};

	// Where places on one sheet may be, in nanometres: x wraps, kept in 0 up to highX (exclusive), and y from lowY up
	// to highY (exclusive).
	struct SheetExtent {
		std::int64_t highX = 0;
		std::int64_t lowY = 0;
		std::int64_t highY = 0;
	};

	// A box along the axes of some chunk, in metres east and south of its north-west corner.
	struct MeterBox {
		glm::dvec2 low{0.0};
		glm::dvec2 size{0.0};

		bool isWithin(double meters, glm::dvec2 spot) const {
			const glm::dvec2 gap = glm::max(glm::max(low - spot, spot - (low + size)), glm::dvec2(0.0));
			return glm::dot(gap, gap) <= meters * meters;
		}
	};

	// A box laid from a place in the axes there, as a chunk sees it. The two may be turned from each other.
	struct BoxInChunk {
		glm::dvec2 corner{0.0};		// the place it is laid from, in the chunk's axes
		glm::dvec2 east{1.0, 0.0};	// its own axes, in the chunk's
		glm::dvec2 south{0.0, 1.0};
		glm::vec2  size{0.0F};
		MeterBox   around;		   // holds the whole box
		bool	   isTurned = false; // then `around` holds more than the box; else it is the box

		// Whether a spot of the chunk is in the box, edges included.
		bool holds(glm::dvec2 metersFromCorner) const {
			const glm::dvec2 gap = metersFromCorner - corner;
			const glm::vec2	 at(glm::dot(gap, east), glm::dot(gap, south));
			return at.x >= 0.0F && at.x <= size.x && at.y >= 0.0F && at.y <= size.y;
		}
	};

	class WorldGrid {
	  public:
		// The planet's main sheet. Refuses a radius outside 0.1 to 10 Earth radii.
		static std::optional<WorldGrid> planet(double radiusMeters);

		// A main sheet of a given size, for tests that need a small wrapping sheet.
		static WorldGrid wrappingSheet(std::int32_t columnsAround, std::int32_t rowsEachWay);

		// Installs a grid as the active one for its lifetime, over any grid already active,
		// which is active again when it ends, so a test can lay its own sheet over its test
		// program's. Scopes end in the reverse order they began. The active grid is a plain
		// pointer: install it before, and keep it past, every thread that reads points.
		class Scope;

		static const WorldGrid& active();
		static bool				hasActive();

		bool operator==(const WorldGrid&) const = default;

		std::int32_t columnsAround() const { return columns; }
		std::int32_t rowsEachWay() const { return rows; }
		std::int64_t widthNanometers() const;
		std::int64_t frameReachNanometers() const;
		SheetExtent	 extent(Sheet sheet) const;
		bool		 contains(ChunkCoordinate chunk) const;

		// The chunk of a band and a number in it (ChunkCoordinate::band), absent when the world has none.
		std::optional<ChunkCoordinate> chunkNamed(std::int32_t band, std::int32_t number) const;

		// The chunk's corners in order round it, on its ground's edge: what to draw or measure for its shape.
		PointRing outline(ChunkCoordinate chunk) const;

		// The chunks that touch `chunk`, at an edge or a corner, north to south and each row west to east. How many
		// there are varies: a chunk at the world's edge has fewer.
		std::vector<ChunkCoordinate> neighbors(ChunkCoordinate chunk) const;

		// The chunk cut into pieces about `aboutMeters` on a side, which cover it with none left over and share no
		// ground: strips from the north, each strip's pieces from the west.
		std::vector<ChunkPiece> pieces(ChunkCoordinate chunk, double aboutMeters) const;

		// A place in metres east and south of the chunk's north-west corner, on this grid rather than the active one and
		// with no limit on how far off it is.
		glm::dvec2 metersFromCorner(ChunkCoordinate chunk, WorldPoint point) const;

		// The box of a size in metres east and south of `low`, laid in the axes at `low`, as `chunk` sees it.
		BoxInChunk boxInChunk(ChunkCoordinate chunk, WorldPoint low, glm::vec2 sizeMeters) const;

		// A box in `chunk`'s axes that holds all of `other`'s ground.
		MeterBox boxRound(ChunkCoordinate other, ChunkCoordinate chunk) const;

		// A number for the cell of `cellSize` a place is in, which no other cell of its chunk has.
		std::uint32_t cellInChunk(WorldPoint point, CellSize cellSize) const;

		// How far a place lies outside a chunk's ground, 0 inside it.
		double metersToChunk(ChunkCoordinate chunk, WorldPoint point) const;

		// Each answer wraps the column on a sheet that wraps; a chunk or cell past a
		// sheet's edge is absent.
		std::optional<ChunkCoordinate> neighbor(ChunkCoordinate chunk, std::int32_t columnSteps, std::int32_t rowSteps) const;
		// The chunk a step from `chunk` names when building ground: the column wrapped as neighbor wraps it, the row
		// unbounded, since a chunk in a sheet's last row still builds its margin past the edge, where neighbor names
		// none (docs/technical/world-coordinates.md 8). Never a chunk to load.
		ChunkCoordinate marginNeighbor(ChunkCoordinate chunk, std::int32_t columnSteps, std::int32_t rowSteps) const;
		// The chunks a circle reaches, into `out` (cleared first), which a caller keeps to reuse.
		void						   chunksNear(WorldPoint point, float radiusMeters, std::vector<ChunkCoordinate>& out) const;
		std::vector<ChunkCoordinate>   chunksCovering(const PointRing& ring) const;
		WorldCell					   cell(WorldPoint point, CellSize cellSize) const;
		// A place by the middle of a cell of `cellSize`, and how far from it a place in the cell can be.
		WorldPoint				cellCenter(WorldCell cell, CellSize cellSize) const;
		static constexpr double metersFromCellCenter(CellSize cellSize) {
			constexpr double kHalfDiagonal = 0.7071067811865476; // of a square of side 1, rounded up
			return static_cast<double>(cellSize.nanometers()) * 1e-9 * kHalfDiagonal;
		}
		// A distance no place in the cell is nearer to `point` than, 0 for the cell the point is in.
		float metersToCell(WorldPoint point, WorldCell cell, CellSize cellSize) const;
		// The widest radius cellsNear and chunksNear take.
		double widestSearchMeters() const;
		// The cells of `cellSize` a circle reaches, into `out` (cleared first), which a caller keeps to reuse.
		void						   cellsNear(WorldPoint point, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out) const;
		// Those of them that a narrower circle doesn't reach.
		void cellsBetween(WorldPoint point, float narrowerMeters, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out) const;

		// The cells and chunks a box touches, edges included: a low corner and a size in metres east and south,
		// at most a frame's reach on an axis. Cells come column by column from the low corner's, each column's
		// rows north to south; chunks row by row, each row's columns west to east. Both orders are the box's own
		// steps, so they read the same wherever the box is.
		std::vector<WorldCell>		 cellsCovering(WorldPoint low, glm::dvec2 sizeMeters, CellSize cellSize) const;
		std::vector<ChunkCoordinate> chunksCovering(WorldPoint low, glm::dvec2 sizeMeters) const;
		// cellsCovering's cells in its order without a list, for a walk per query on a hot path; `visit` returns false
		// to stop, and so does this.
		template <typename Visit> bool eachCellCovering(WorldPoint low, glm::dvec2 sizeMeters, CellSize cellSize, Visit&& visit) const {
			const std::int64_t size = cellSize.nanometers();
			const CellSpan	   span = cellSpanCovering(low, sizeMeters, size);
			const WorldCell	   first = cell(low, cellSize);
			const CellBounds   bounds = cellBounds(first.sheet(), size);
			for (std::int64_t column = 0; column <= span.lastColumnStep; ++column) {
				for (std::int64_t row = 0; row <= span.lastRowStep; ++row) {
					const std::optional<WorldCell> stepped = steppedCell(first, {.columnSteps = column, .rowSteps = row}, bounds);
					if (stepped.has_value() && !visit(*stepped)) {
						return false;
					}
				}
			}
			return true;
		}

		// The lattice of cells of a nominal size (section 8). A size that divides the width into a
		// multiple of closingMultiple cells is kept; any other takes the nearest whole multiple of
		// closingMultiple cells around (a lattice read at several frequencies passes the multiple
		// that closes them all). North to south the nominal size stands.
		Lattice lattice(double nominalCellMeters, std::int32_t closingMultiple = 1) const;

		// A place as those lattices take it. For a noise read alone: it says nothing of how far apart two places are.
		struct NoiseSpot {
			std::int64_t x = 0;
			std::int64_t y = 0;
		};
		NoiseSpot noiseSpot(WorldPoint point) const;
		NoiseSpot noiseSpot(WorldCell cell, CellSize cellSize) const; // one spot for the whole cell

		// Where the sheet's metres are on a planet of that radius: the main sheet's cylinder.
		worldgen::SheetMapping sheetMapping(double planetRadiusMeters) const;

		// Whether adding the offset would carry the point past its sheet's edge.
		bool leaves(WorldPoint point, glm::vec2 offsetMeters) const;
		bool leaves(WorldPoint point, glm::dvec2 offsetMeters) const;

	  private:
		WorldGrid(std::int32_t columnsAround, std::int32_t rowsEachWay);

		struct CellStep {
			std::int64_t columnSteps;
			std::int64_t rowSteps;
		};

		// Calls `visit` with each step from the point's cell to a cell the circle reaches, rows north to south, each
		// row's columns west to east, but for those a narrower circle reaches, when there is one.
		template <typename Visit>
		void eachCellStepNear(
			WorldPoint point, std::optional<float> narrowerMeters, float radiusMeters, std::int64_t cellNanometers, Visit&& visit
		) const;
		void appendCellsNear(
			WorldPoint point, std::optional<float> narrowerMeters, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out
		) const;
		// How many cells past the low corner's a box reaches, each way; -1 for a box of negative size.
		struct CellSpan {
			std::int64_t lastColumnStep = -1;
			std::int64_t lastRowStep = -1;
		};
		CellSpan cellSpanCovering(WorldPoint low, glm::dvec2 sizeMeters, std::int64_t cellNanometers) const;
		// The cells a sheet has: columns from 0 up to endColumn, rows from lowestRow up to endRow.
		struct CellBounds {
			std::int64_t endColumn;
			std::int64_t lowestRow;
			std::int64_t endRow;
		};
		CellBounds cellBounds(Sheet sheet, std::int64_t cellNanometers) const;
		// The cell a step from `from` lands on: the column wrapped on a sheet that wraps, absent past an edge.
		static std::optional<WorldCell> steppedCell(WorldCell from, CellStep step, const CellBounds& bounds);

		std::int32_t columns = 0;
		std::int32_t rows = 0;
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

namespace std {
	template <>
	struct hash<world::WorldCell> {
		size_t operator()(const world::WorldCell& cell) const noexcept;
	};
} // namespace std
