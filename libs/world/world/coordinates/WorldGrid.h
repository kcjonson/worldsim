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

	// The box of whole chunks a sheet's places lie in, in nanometres, the high sides exclusive, and the distance round
	// the sheet where x wraps, zero where it doesn't. The main sheet fills its box. A cap is the disc inside its own.
	struct SheetExtent {
		std::int64_t lowX = 0;
		std::int64_t highX = 0;
		std::int64_t lowY = 0;
		std::int64_t highY = 0;
		std::int64_t period = 0;
	};

	// How far a direction turns between two sheets' axes, from +x toward +y (clockwise on the screen), from -pi to pi.
	struct SheetTurn {
		double radians = 0.0;
		double cosine = 1.0;
		double sine = 0.0;

		glm::dvec2 applied(glm::dvec2 direction) const {
			return {cosine * direction.x - sine * direction.y, sine * direction.x + cosine * direction.y};
		}
		glm::vec2 applied(glm::vec2 direction) const { return glm::vec2(applied(glm::dvec2(direction))); }

		bool operator==(const SheetTurn&) const = default;
	};

	// A place in another sheet's numbers, and the turn that takes a direction there with it.
	struct Crossing {
		WorldPoint point;
		SheetTurn  turn;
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

		std::int32_t columnsAround() const { return columns; }
		std::int32_t rowsEachWay() const { return rows; }
		std::int64_t widthNanometers() const;
		std::int64_t frameReachNanometers() const;
		// How far past its sheet's edge a point may lie in home form: the whole chunks in a frame's reach.
		std::int64_t homeReachNanometers() const;
		SheetExtent	 extent(Sheet sheet) const;
		// A chunk of the main sheet's rows, or one with ground within a cap's radius and the 8 m it runs on under the main
		// sheet's edge.
		bool contains(ChunkCoordinate chunk) const;

		// The same place on the other sheet, and the turn there (section 2.4): from the main sheet the cap of the point's
		// own side of the equator, from a cap the main sheet. Each point goes by itself, to within about 1 nm on
		// the smallest planet, 3 on Earth, and 20 on the largest.
		// The answer can lie past that sheet's edge, in home form, but no more than homeReachNanometers past it: a place
		// farther from the line is refused, asserted and in a release build answered with itself.
		Crossing across(WorldPoint point) const;
		// Whether the point is on the sheet whose side of the line it stands on. The main sheet's rows decide.
		bool isNative(WorldPoint point) const;
		// The one form a place is stored in; the point itself when it is native already. Any point has one, however far past
		// its sheet's edge.
		WorldPoint native(WorldPoint point) const;
		// How a mover moves: the offset added, in the axes of the point's sheet, and the result made native, with the turn
		// its directions take, zero unless it changed sheet. The sum stops homeReachNanometers past the sheet's extent on
		// each axis, before it is made native, so an offset that would go farther lands short.
		Crossing step(WorldPoint point, glm::dvec2 offsetMeters) const;
		// The turn from axes with north up and east right at the point to its sheet's own: none on the main sheet. At a
		// pole, longitude 0's.
		SheetTurn northUpTurn(WorldPoint point) const;

		// The chunk a number of steps along `chunk`'s own sheet, the column wrapped where the sheet wraps; none past the
		// sheet's edge.
		std::optional<ChunkCoordinate> neighbor(ChunkCoordinate chunk, std::int32_t columnSteps, std::int32_t rowSteps) const;
		// The chunk a step from `chunk` names when building ground: the column wrapped as neighbor wraps it, the row
		// unbounded, since a chunk in a sheet's last row still builds its margin past the edge, where neighbor names
		// none (docs/technical/world-coordinates.md 8). Never a chunk to load.
		ChunkCoordinate marginNeighbor(ChunkCoordinate chunk, std::int32_t columnSteps, std::int32_t rowSteps) const;
		// The chunks a circle reaches, into `out` (cleared first), which a caller keeps to reuse: the point's own sheet's,
		// then those over the line. A cap chunk the line runs through counts for any part of it, and over the line the
		// circle is taken a hair large (by its radius squared over the cap's radius), never small. One over a pole that
		// reaches the line takes the whole way round it.
		void						   chunksNear(WorldPoint point, float radiusMeters, std::vector<ChunkCoordinate>& out) const;
		// The chunks a ring touches, in the same order: over the line the ring is its corners taken across.
		std::vector<ChunkCoordinate>   chunksCovering(const PointRing& ring) const;
		WorldCell					   cell(WorldPoint point, CellSize cellSize) const;
		// The larger of the column and row steps between two chunks, the columns counted the short way round on a
		// sheet that wraps. Chunks on different sheets are as far apart as an int32 holds.
		std::int32_t chebyshevDistance(ChunkCoordinate from, ChunkCoordinate to) const;
		// The cells of `cellSize` a circle reaches, on both sheets as chunksNear answers, into `out` (cleared first), which
		// a caller keeps to reuse.
		void						   cellsNear(WorldPoint point, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out) const;

		// The cells and chunks of the low corner's own sheet a box touches, edges included: a low corner and a size in
		// metres along the sheet's axes, at most a frame's reach on an axis. A box is square to one sheet only, so what
		// must reach over a line asks with a ring or a circle. Cells come column by column from the low corner's, each column's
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

		// The lattice of cells of a nominal size (section 8). A size that divides the width into a
		// multiple of closingMultiple cells is kept; any other takes the nearest whole multiple of
		// closingMultiple cells around (a lattice read at several frequencies passes the multiple
		// that closes them all). North to south the nominal size stands.
		Lattice lattice(double nominalCellMeters, std::int32_t closingMultiple = 1) const;

		// Where a sheet's metres are on a planet of that radius.
		worldgen::SheetMapping sheetMapping(double planetRadiusMeters, Sheet sheet = Sheet::Main) const;

		// Whether adding the offset would carry the point past its sheet's edge.
		bool leaves(WorldPoint point, glm::vec2 offsetMeters) const;
		bool leaves(WorldPoint point, glm::dvec2 offsetMeters) const;

	  private:
		friend class Frame;
		friend class WorldPoint;
		friend glm::dvec2 offsetExact(WorldPoint from, WorldPoint to);
		friend double	  distanceMeters(WorldPoint a, WorldPoint b);
		friend WorldPoint operator+(WorldPoint point, glm::dvec2 offsetMeters);
		friend WorldPoint lerp(WorldPoint a, WorldPoint b, double t);

		WorldGrid(std::int32_t columnsAround, std::int32_t rowsEachWay);

		// The main sheet's edge, from the equator: the join lines are at plus and minus this.
		std::int64_t lineNanometers() const;
		// How far past `sheet`'s edge a place built or moved from native ground may lie. Nothing on the main sheet: until
		// the line opens (section 13, step 19t) it is the end of the world, and everything stops just inside it.
		std::int64_t openPastEdge(Sheet sheet) const;
		// Where the point is in `sheet`'s numbers, at any distance from the line; none from a pole, which the main sheet
		// has no number for, and between the two caps.
		std::optional<WorldPoint::Nanometers> placeOn(Sheet sheet, WorldPoint point) const;
		// The point in `sheet`'s numbers, when it lies no more than homeReachNanometers past that sheet's edge.
		std::optional<Crossing> numberedOn(Sheet sheet, WorldPoint point) const;
		Crossing				nativeForm(WorldPoint point) const;
		// The sheet over the line nearest the point.
		Sheet sheetAcross(WorldPoint point) const;
		// The turn that goes with taking the point to that place on `sheet`.
		SheetTurn turnAt(WorldPoint point, Sheet sheet, WorldPoint::Nanometers place) const;
		// The turn from the main sheet's axes to a cap's at main-sheet x.
		SheetTurn	 turnToCap(Sheet cap, std::int64_t mainX) const;
		std::int64_t mainXOf(WorldPoint onCap) const;
		// `to` less `from` in the axes of `from`'s sheet, for points on two sheets; none past 16 km, where the sheets
		// disagree too much about size for one offset to mean anything.
		std::optional<glm::dvec2> offsetAcross(WorldPoint from, WorldPoint to) const;
		// The distance over the globe times the local scale halfway.
		double globeDistanceMeters(WorldPoint a, WorldPoint b) const;

		// Whether a square of the cap's own numbering has ground of the cap in it.
		bool capHoldsSquare(std::int64_t column, std::int64_t row, std::int64_t sizeNanometers) const;

		struct Disc {
			WorldPoint	 center;
			std::int64_t radiusNanometers = 0;
		};
		// The circle on `far` that holds the given one taken across; none when it doesn't reach the line to it.
		std::optional<Disc> overTheLine(const Disc& disc, Sheet far) const;
		void				appendChunksNear(const Disc& disc, std::vector<ChunkCoordinate>& out) const;
		void				appendCellsNear(const Disc& disc, CellSize cellSize, std::vector<WorldCell>& out) const;
		void				appendChunksTouching(const PointRing& ring, std::vector<ChunkCoordinate>& out) const;

		struct CellStep {
			std::int64_t columnSteps;
			std::int64_t rowSteps;
		};

		// Calls `visit` with each step from the point's cell to a cell the circle reaches, rows north to south, each
		// row's columns west to east.
		template <typename Visit>
		void eachCellStepNear(const Disc& disc, std::int64_t cellNanometers, Visit&& visit) const;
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
		double		 capRadius = 0.0;	 // rho of section 2.3, in nanometres
		std::int64_t capRadiusFloor = 0; // the same in whole nanometres: a cap's native places are at most this from its pole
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
