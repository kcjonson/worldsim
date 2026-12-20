#pragma once

// The sheets a world is laid on, and the one way to get from a chunk or a point to
// the chunks and cells around it. docs/technical/world-coordinates.md sections 2 and 3.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/Lattice.h"
#include "world/coordinates/Sheet.h"
#include "world/coordinates/WorldPoint.h"

#include <worldgen/sampling/SheetMapping.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace world {

	// A square cell size that divides a chunk, so cells line up with chunks and wrap
	// with the sheet. Other sizes are refused here, once, rather than at every lookup.
	class CellSize {
	  public:
		static constexpr std::optional<CellSize> fromMillimeters(std::int64_t millimeters) {
			constexpr std::int64_t kChunkMillimeters = 512'000;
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

	struct WorldCell {
		Sheet		 sheet = Sheet::Main;
		std::int64_t column = 0;
		std::int64_t row = 0;

		bool operator==(const WorldCell&) const = default;
	};

	// Where places on one sheet may be, in nanometres: x from lowX up to highX
	// (exclusive), y from lowY up to highY (exclusive). On a sheet that wraps x is
	// kept in 0 up to the width.
	struct SheetExtent {
		bool		 wraps = false;
		std::int64_t lowX = 0;
		std::int64_t highX = 0;
		std::int64_t lowY = 0;
		std::int64_t highY = 0;
	};

	class WorldGrid {
	  public:
		// The planet's main sheet. Refuses a radius outside 0.1 to 10 Earth radii.
		static std::optional<WorldGrid> planet(double radiusMeters);

		// One sheet laid from the landing: chunk (0,0) at the landing, no wrap, and
		// rows and columns as far as a point's encoding holds.
		static WorldGrid landingLaid();

		// A main sheet of a given size, for tests that need a small wrapping sheet.
		static WorldGrid wrappingSheet(std::int32_t columnsAround, std::int32_t rowsEachWay);

		// Installs a grid as the active one for its lifetime, over any grid already active,
		// which is active again when it ends, so a test can lay its own sheet over its test
		// program's. Scopes end in the reverse order they began. The active grid is a plain
		// pointer: install it before, and keep it past, every thread that reads points.
		class Scope;

		static const WorldGrid& active();
		static bool				hasActive();

		bool		 wraps() const { return columns != 0; }
		std::int32_t columnsAround() const { return columns; }
		std::int32_t rowsEachWay() const { return rows; }
		std::int64_t widthNanometers() const;
		std::int64_t frameReachNanometers() const;
		SheetExtent	 extent(Sheet sheet) const;
		bool		 contains(ChunkCoordinate chunk) const;

		// Each answer wraps the column on a sheet that wraps; a chunk or cell past a
		// sheet's edge is absent.
		std::optional<ChunkCoordinate> neighbor(ChunkCoordinate chunk, std::int32_t columnSteps, std::int32_t rowSteps) const;
		// The chunks a circle reaches, into `out` (cleared first), which a caller keeps to reuse.
		void						   chunksNear(WorldPoint point, float radiusMeters, std::vector<ChunkCoordinate>& out) const;
		std::vector<ChunkCoordinate>   chunksCovering(const PointRing& ring) const;
		WorldCell					   cell(WorldPoint point, CellSize cellSize) const;
		// The larger of the column and row steps between two chunks, the columns counted the short way round on a
		// sheet that wraps. Chunks on different sheets are as far apart as an int32 holds.
		std::int32_t chebyshevDistance(ChunkCoordinate from, ChunkCoordinate to) const;
		std::vector<WorldCell>		   cellsNear(WorldPoint point, float radiusMeters, CellSize cellSize) const;

		// The cells and chunks a box touches, edges included: a low corner and a size in metres east and north,
		// at most a frame's reach on an axis. Cells come column by column from the low corner's, each column's
		// rows south to north; chunks row by row, each row's columns west to east. Both orders are the box's own
		// steps, so they read the same wherever the box is.
		std::vector<WorldCell>		 cellsCovering(WorldPoint low, glm::dvec2 sizeMeters, CellSize cellSize) const;
		std::vector<ChunkCoordinate> chunksCovering(WorldPoint low, glm::dvec2 sizeMeters) const;
		// cellsCovering's cells in its order without a list, for a walk per query on a hot path; `visit` returns false
		// to stop, and so does this.
		template <typename Visit> bool eachCellCovering(WorldPoint low, glm::dvec2 sizeMeters, CellSize cellSize, Visit&& visit) const {
			const std::int64_t size = cellSize.nanometers();
			const CellSpan	   span = cellSpanCovering(low, sizeMeters, size);
			const WorldCell	   first = cell(low, cellSize);
			for (std::int64_t column = 0; column <= span.lastColumnStep; ++column) {
				for (std::int64_t row = 0; row <= span.lastRowStep; ++row) {
					const std::optional<WorldCell> stepped = steppedCell(first, {.columnSteps = column, .rowSteps = row}, size);
					if (stepped.has_value() && !visit(*stepped)) {
						return false;
					}
				}
			}
			return true;
		}

		// The lattice of cells of a nominal size (section 8). Where the sheet wraps, a size that
		// divides the width into a multiple of closingMultiple cells is kept; any other takes the
		// nearest whole multiple of closingMultiple cells around (a lattice read at several
		// frequencies passes the multiple that closes them all). North to south, and on a sheet
		// that does not wrap, the nominal size stands.
		Lattice lattice(double nominalCellMeters, std::int32_t closingMultiple = 1) const;

		// Where the sheet's metres are on the planet: the landing projection on the landing-laid sheet,
		// the main sheet's cylinder on one that wraps (which ignores the landing).
		worldgen::SheetMapping sheetMapping(double planetRadiusMeters, double landingLatDeg, double landingLonDeg) const;

		// Whether adding the offset would carry the point past its sheet's edge.
		bool leaves(WorldPoint point, glm::vec2 offsetMeters) const;
		bool leaves(WorldPoint point, glm::dvec2 offsetMeters) const;

	  private:
		WorldGrid(std::int32_t columnsAround, std::int32_t rowsEachWay);

		struct CellStep {
			std::int64_t columnSteps;
			std::int64_t rowSteps;
		};

		// Calls `visit` with each step from the point's cell to a cell the circle reaches, rows south to north, each
		// row's columns west to east.
		template <typename Visit> void eachCellStepNear(WorldPoint point, float radiusMeters, std::int64_t cellNanometers, Visit&& visit) const;
		// How many cells past the low corner's a box reaches, each way; -1 for a box of negative size.
		struct CellSpan {
			std::int64_t lastColumnStep = -1;
			std::int64_t lastRowStep = -1;
		};
		CellSpan cellSpanCovering(WorldPoint low, glm::dvec2 sizeMeters, std::int64_t cellNanometers) const;
		// The cell a step from `from` lands on: the column wrapped on a sheet that wraps, absent past an edge.
		std::optional<WorldCell> steppedCell(WorldCell from, CellStep step, std::int64_t cellNanometers) const;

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

	// The chunk the chunk manager and placement hold a point in: the chunk of its sheet millimetres taken the short way
	// round from the sheet's zero, with no wrap, which is how nav's mesh and sight number chunks too until the main
	// sheet takes its period. Step 17 makes it `point.chunk()` (docs/technical/world-coordinates.md 13).
	[[nodiscard]] ChunkCoordinate heldChunkOf(WorldPoint point);

	// The held chunks a box touches, edges included: a low corner and a size in metres east and north, numbered from
	// heldChunkOf(low) without a wrap, row by row, each row's columns west to east. A box that crosses the half-width
	// line eastward names columns past W/2-1, the same way the chunk manager's spans do, though heldChunkOf of a point
	// there counts from -W/2. Empty for a negative size. Step 17 makes it WorldGrid::chunksCovering.
	[[nodiscard]] std::vector<ChunkCoordinate> heldChunksCovering(WorldPoint low, glm::dvec2 sizeMeters);

} // namespace world

namespace std {
	template <>
	struct hash<world::WorldCell> {
		size_t operator()(const world::WorldCell& cell) const noexcept;
	};
} // namespace std
