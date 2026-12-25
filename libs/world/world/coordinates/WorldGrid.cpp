#include "WorldGrid.h"

#include "world/coordinates/Frame.h"
#include "world/coordinates/Nanometers.h"

#include <core/Int128.h>
#include <core/IntegerDivision.h>
#include <predicates/Predicates.h>
#include <worldgen/data/PhysicalConstants.h>
#include <worldgen/grid/WrappedLattice.h>

#include <glm/common.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numbers>

namespace world {

	namespace {

		using namespace nanometers;

		const WorldGrid* activeGrid = nullptr;

		// The cosine of 45 degrees, written out so that no library call decides the
		// world's layout (section 2.1).
		constexpr double kLifeSizeCosine = 0.70710678118654752;
		constexpr int	 kColumnMultiple = 256;
		constexpr double kSmallestRadiusShare = 0.1;
		constexpr double kLargestRadiusShare = 10.0;

		// Chunks each way from a sheet's zero that a point's encoding holds.
		constexpr std::int32_t kEncodingChunks = static_cast<std::int32_t>(kEncodingLimit / kPerChunk);

		constexpr std::int64_t kPlanetFrameReach = (std::int64_t{1} << 29) * kPerMillimeter;

		bool squareTouchesRing(const geometry::Ring& ring, geometry::Vec2i64 low, std::int64_t size) {
			const geometry::Vec2i64 high{low.x + size, low.y + size};
			for (const geometry::Vec2i64& vertex : ring) {
				if (vertex.x >= low.x && vertex.x <= high.x && vertex.y >= low.y && vertex.y <= high.y) {
					return true;
				}
			}
			if (ring.size() < 3) {
				return false;
			}
			const geometry::Vec2i64 corners[4] = {low, {high.x, low.y}, high, {low.x, high.y}};
			for (const geometry::Vec2i64& corner : corners) {
				if (geometry::pointInPolygon(corner, ring) != geometry::PointInPolygon::Outside) {
					return true;
				}
			}
			for (std::size_t i = 0; i < ring.size(); ++i) {
				const geometry::Vec2i64& edgeStart = ring[i];
				const geometry::Vec2i64& edgeEnd = ring[(i + 1) % ring.size()];
				for (int side = 0; side < 4; ++side) {
					const auto crossing = geometry::intersectSegments(edgeStart, edgeEnd, corners[side], corners[(side + 1) % 4]);
					if (crossing.relation != geometry::SegmentRelation::Disjoint) {
						return true;
					}
				}
			}
			return false;
		}

	} // namespace

	WorldGrid::WorldGrid(std::int32_t columnsAround, std::int32_t rowsEachWay)
		: columns(columnsAround),
		  rows(rowsEachWay) {}

	std::optional<WorldGrid> WorldGrid::planet(double radiusMeters) {
		const double smallest = kSmallestRadiusShare * worldgen::kEarthRadiusMeters;
		const double largest = kLargestRadiusShare * worldgen::kEarthRadiusMeters;
		if (!(radiusMeters >= smallest && radiusMeters <= largest)) {
			return std::nullopt;
		}
		const double	   pi = std::numbers::pi;
		const double	   columnGroups = std::round(2.0 * pi * radiusMeters * kLifeSizeCosine / (static_cast<double>(kChunkSize) * kColumnMultiple));
		const std::int32_t columnsAround = kColumnMultiple * static_cast<std::int32_t>(columnGroups);
		const double	   widthMeters = static_cast<double>(columnsAround) * kChunkSize;
		return WorldGrid(columnsAround, worldgen::SheetMapping::mainSheet(radiusMeters, widthMeters).rowsEachWay());
	}

	WorldGrid WorldGrid::wrappingSheet(std::int32_t columnsAround, std::int32_t rowsEachWay) {
		assert(columnsAround > 0 && columnsAround % kColumnMultiple == 0);
		assert(rowsEachWay > 0 && rowsEachWay <= kEncodingChunks);
		return WorldGrid(columnsAround, rowsEachWay);
	}

	WorldGrid::Scope::Scope(const WorldGrid& grid)
		: installed(grid)
		, previous(activeGrid) {
		activeGrid = &installed;
	}

	WorldGrid::Scope::~Scope() {
		assert(activeGrid == &installed && "world grid scopes end in the reverse order they began");
		activeGrid = previous;
	}

	const WorldGrid& WorldGrid::active() {
		assert(activeGrid != nullptr && "no world grid is installed");
		return *activeGrid;
	}

	bool WorldGrid::hasActive() {
		return activeGrid != nullptr;
	}

	std::int64_t WorldGrid::widthNanometers() const {
		return static_cast<std::int64_t>(columns) * kPerChunk;
	}

	std::int64_t WorldGrid::frameReachNanometers() const {
		return std::min(kPlanetFrameReach, (widthNanometers() - 1) / 4);
	}

	double WorldGrid::widestSearchMeters() const {
		return toMeters(frameReachNanometers());
	}

	SheetExtent WorldGrid::extent(Sheet sheet) const {
		if (sheet != Sheet::Main) {
			// The caps have no chunks until they are built (step 19); a place on one is bounded by the encoding alone.
			return {.highX = kEncodingLimit, .lowY = -kEncodingLimit + 1, .highY = kEncodingLimit};
		}
		const std::int64_t rowLimit = static_cast<std::int64_t>(rows) * kPerChunk;
		return {.highX = widthNanometers(), .lowY = -rowLimit, .highY = rowLimit};
	}

	bool WorldGrid::contains(ChunkCoordinate chunk) const {
		if (chunk.sheet() != Sheet::Main || chunk.row() < -rows || chunk.row() >= rows) {
			return false;
		}
		return chunk.column() >= 0 && chunk.column() < columns;
	}

	std::optional<ChunkCoordinate> WorldGrid::neighbor(ChunkCoordinate chunk, std::int32_t columnSteps, std::int32_t rowSteps) const {
		const std::int64_t column = floorModulo(static_cast<std::int64_t>(chunk.column()) + columnSteps, columns);
		const std::int64_t row = static_cast<std::int64_t>(chunk.row()) + rowSteps;
		if (row < INT32_MIN || row > INT32_MAX) {
			return std::nullopt;
		}
		const ChunkCoordinate result(chunk.sheet(), static_cast<std::int32_t>(column), static_cast<std::int32_t>(row));
		if (!contains(result)) {
			return std::nullopt;
		}
		return result;
	}

	ChunkCoordinate WorldGrid::marginNeighbor(ChunkCoordinate chunk, std::int32_t columnSteps, std::int32_t rowSteps) const {
		assert(chunk.sheet() == Sheet::Main && "the caps have no margin form until they are built");
		const std::int64_t column = floorModulo(static_cast<std::int64_t>(chunk.column()) + columnSteps, columns);
		return {chunk.sheet(), static_cast<std::int32_t>(column), chunk.row() + rowSteps};
	}

	std::optional<ChunkCoordinate> WorldGrid::chunkNamed(std::int32_t band, std::int32_t number) const {
		// band() is its own inverse
		const ChunkCoordinate chunk(Sheet::Main, number, ChunkCoordinate(Sheet::Main, number, band).band());
		return contains(chunk) ? std::optional(chunk) : std::nullopt;
	}

	PointRing WorldGrid::outline(ChunkCoordinate chunk) const {
		constexpr double kSide = kChunkSize;
		return {
			WorldPoint::fromCorner(*this, chunk),
			WorldPoint::fromCorner(*this, chunk, {kSide, 0.0}),
			WorldPoint::fromCorner(*this, chunk, {kSide, kSide}),
			WorldPoint::fromCorner(*this, chunk, {0.0, kSide}),
		};
	}

	std::vector<ChunkCoordinate> WorldGrid::neighbors(ChunkCoordinate chunk) const {
		std::vector<ChunkCoordinate> result;
		result.reserve(8);
		for (std::int32_t rowSteps = -1; rowSteps <= 1; ++rowSteps) {
			for (std::int32_t columnSteps = -1; columnSteps <= 1; ++columnSteps) {
				if (columnSteps == 0 && rowSteps == 0) {
					continue;
				}
				if (const std::optional<ChunkCoordinate> beside = neighbor(chunk, columnSteps, rowSteps)) {
					result.push_back(*beside);
				}
			}
		}
		return result;
	}

	std::vector<ChunkPiece> WorldGrid::pieces(ChunkCoordinate chunk, double aboutMeters) const {
		assert(aboutMeters > 0.0);
		constexpr double		kSide = kChunkSize;
		const int				perSide = std::max(static_cast<int>(std::lround(kSide / aboutMeters)), 1);
		const double			side = kSide / perSide;
		std::vector<ChunkPiece> result;
		result.reserve(static_cast<std::size_t>(perSide) * static_cast<std::size_t>(perSide));
		for (int strip = 0; strip < perSide; ++strip) {
			for (int along = 0; along < perSide; ++along) {
				result.push_back(ChunkPiece(WorldPoint::fromCorner(*this, chunk, glm::dvec2(along, strip) * side), glm::dvec2(side)));
			}
		}
		return result;
	}

	WorldPoint ChunkPiece::at(double across, double down) const {
		return corner + glm::dvec2(across, down) * sizeMeters;
	}

	WorldPoint ChunkPiece::inChunkBy(double across, double down, glm::dvec2 metersAway) const {
		constexpr double kLast = kChunkSize - 0.001;
		const glm::dvec2 inChunk = corner.metersFromCorner() + glm::dvec2(across, down) * sizeMeters + metersAway;
		return WorldPoint::fromCorner(corner.chunk(), glm::clamp(inChunk, glm::dvec2(0.0), glm::dvec2(kLast)));
	}

	glm::dvec2 WorldGrid::metersFromCorner(ChunkCoordinate chunk, WorldPoint point) const {
		const WorldPoint::Nanometers gap = WorldPoint::difference(*this, WorldPoint::fromCorner(*this, chunk), point);
		return {toMeters(gap.x), toMeters(gap.y)};
	}

	BoxInChunk WorldGrid::boxInChunk(ChunkCoordinate chunk, WorldPoint low, glm::vec2 sizeMeters) const {
		const glm::dvec2 corner = metersFromCorner(chunk, low);
		return {.corner = corner, .size = sizeMeters, .around = {.low = corner, .size = glm::dvec2(sizeMeters)}};
	}

	MeterBox WorldGrid::boxRound(ChunkCoordinate other, ChunkCoordinate chunk) const {
		return {.low = metersFromCorner(chunk, WorldPoint::fromCorner(*this, other)), .size = glm::dvec2(kChunkSize)};
	}

	std::uint32_t WorldGrid::cellInChunk(WorldPoint point, CellSize cellSize) const {
		assert(point.isSomewhere() && "nowhere is in no cell");
		const std::int64_t			 size = cellSize.nanometers();
		const std::int64_t			 perSide = kPerChunk / size;
		const WorldPoint::Nanometers place = point.nanometers();
		assert(perSide <= UINT16_MAX);
		return static_cast<std::uint32_t>(floorModulo(place.y, kPerChunk) / size * perSide + floorModulo(place.x, kPerChunk) / size);
	}

	double WorldGrid::metersToChunk(ChunkCoordinate chunk, WorldPoint point) const {
		constexpr double kSide = kChunkSize;
		const glm::dvec2 inChunk = metersFromCorner(chunk, point);
		const double	 outsideX = std::max({-inChunk.x, 0.0, inChunk.x - kSide});
		const double	 outsideY = std::max({-inChunk.y, 0.0, inChunk.y - kSide});
		return std::sqrt(outsideX * outsideX + outsideY * outsideY);
	}

	template <typename Visit>
	void WorldGrid::eachCellStepNear(
		WorldPoint point, std::optional<float> narrowerMeters, float radiusMeters, std::int64_t cellNanometers, Visit&& visit
	) const {
		assert(radiusMeters >= 0.0F);
		const std::int64_t radius = fromMeters(radiusMeters);
		assert(radius <= frameReachNanometers() && "a search wider than a frame's reach");

		const WorldPoint::Nanometers place = point.nanometers();
		const std::int64_t			 insideX = floorModulo(place.x, cellNanometers);
		const std::int64_t			 insideY = floorModulo(place.y, cellNanometers);
		const std::int64_t			 stepsEachWay = radius / cellNanometers + 1;
		const geometry::Int128		 radiusSquared = geometry::Int128::product(radius, radius);
		const std::int64_t			 narrower = fromMeters(narrowerMeters.value_or(0.0F));
		const geometry::Int128		 narrowerSquared = geometry::Int128::product(narrower, narrower);

		const auto nearestGap = [cellNanometers](std::int64_t step, std::int64_t inside) -> std::int64_t {
			if (step > 0) {
				return step * cellNanometers - inside;
			}
			if (step < 0) {
				return inside - (step + 1) * cellNanometers;
			}
			return 0;
		};

		for (std::int64_t rowStep = -stepsEachWay; rowStep <= stepsEachWay; ++rowStep) {
			const std::int64_t	   gapY = nearestGap(rowStep, insideY);
			const geometry::Int128 gapYSquared = geometry::Int128::product(gapY, gapY);
			for (std::int64_t columnStep = -stepsEachWay; columnStep <= stepsEachWay; ++columnStep) {
				const std::int64_t gapX = nearestGap(columnStep, insideX);
				const geometry::Int128 gapSquared = geometry::Int128::product(gapX, gapX) + gapYSquared;
				if (gapSquared <= radiusSquared && !(narrowerMeters.has_value() && gapSquared <= narrowerSquared)) {
					visit(CellStep{.columnSteps = columnStep, .rowSteps = rowStep});
				}
			}
		}
	}

	void WorldGrid::chunksNear(WorldPoint point, float radiusMeters, std::vector<ChunkCoordinate>& out) const {
		out.clear();
		const ChunkCoordinate center = point.chunk();
		eachCellStepNear(point, std::nullopt, radiusMeters, kPerChunk, [&](const CellStep& step) {
			const std::optional<ChunkCoordinate> chunk =
				neighbor(center, static_cast<std::int32_t>(step.columnSteps), static_cast<std::int32_t>(step.rowSteps));
			if (chunk) {
				out.push_back(*chunk);
			}
		});
	}

	std::vector<ChunkCoordinate> WorldGrid::chunksCovering(const PointRing& ring) const {
		if (ring.empty()) {
			return {};
		}
		const Frame			 frame = Frame::atCorner(ring.front().chunk());
		const geometry::Ring local = frame.millimeters(ring);

		geometry::Vec2i64 lowest = local.front();
		geometry::Vec2i64 highest = local.front();
		for (const geometry::Vec2i64& vertex : local) {
			lowest = {std::min(lowest.x, vertex.x), std::min(lowest.y, vertex.y)};
			highest = {std::max(highest.x, vertex.x), std::max(highest.y, vertex.y)};
		}

		const ChunkCoordinate		 anchor = ring.front().chunk();
		std::vector<ChunkCoordinate> result;
		for (std::int64_t row = floorDivide(lowest.y, kChunkMillimeters); row <= floorDivide(highest.y, kChunkMillimeters); ++row) {
			for (std::int64_t column = floorDivide(lowest.x, kChunkMillimeters); column <= floorDivide(highest.x, kChunkMillimeters);
				 ++column) {
				if (!squareTouchesRing(local, {column * kChunkMillimeters, row * kChunkMillimeters}, kChunkMillimeters)) {
					continue;
				}
				const std::optional<ChunkCoordinate> chunk =
					neighbor(anchor, static_cast<std::int32_t>(column), static_cast<std::int32_t>(row));
				if (chunk) {
					result.push_back(*chunk);
				}
			}
		}
		return result;
	}

	WorldCell WorldGrid::cell(WorldPoint point, CellSize cellSize) const {
		assert(point.isSomewhere() && "nowhere is in no cell");
		const WorldPoint::Nanometers place = point.nanometers();
		return {point.sheet(), floorDivide(place.x, cellSize.nanometers()), floorDivide(place.y, cellSize.nanometers())};
	}

	WorldPoint WorldGrid::cellCenter(WorldCell cell, CellSize cellSize) const {
		const std::int64_t size = cellSize.nanometers();
		return WorldPoint::onSheet(*this, cell.sheet(), {.x = cell.column * size + size / 2, .y = cell.row * size + size / 2});
	}

	float WorldGrid::metersToCell(WorldPoint point, WorldCell cell, CellSize cellSize) const {
		assert(point.sheet() == cell.sheet() && "a cell of another sheet");
		const std::int64_t			 size = cellSize.nanometers();
		const std::int64_t			 width = extent(cell.sheet()).highX;
		const WorldPoint::Nanometers place = point.nanometers();
		// Each way round from the cell's near side; the cell is as wide as it is whichever way is shorter.
		const std::int64_t pastWest = floorModulo(place.x - cell.column * size, width);
		const std::int64_t gapX = pastWest < size ? 0 : std::min(pastWest - size, width - pastWest);
		const std::int64_t pastNorth = place.y - cell.row * size;
		const std::int64_t gapY = std::max({-pastNorth, std::int64_t{0}, pastNorth - size});
		const double	   metersX = toMeters(gapX);
		const double	   metersY = toMeters(gapY);
		return static_cast<float>(std::sqrt(metersX * metersX + metersY * metersY));
	}

	std::uint64_t WorldCell::drawNumber() const {
		const std::uint64_t place = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(column)) << 32) | static_cast<std::uint32_t>(row);
		return place ^ (static_cast<std::uint64_t>(sheetBits) * 0x9e3779b97f4a7c15ULL);
	}

	std::string cellText(WorldCell cell) {
		return std::to_string(cell.column) + "," + std::to_string(static_cast<std::int64_t>(cell.row)) + "," + std::to_string(static_cast<std::int64_t>(cell.sheetBits));
	}

	void WorldGrid::cellsNear(WorldPoint point, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out) const {
		out.clear();
		appendCellsNear(point, std::nullopt, radiusMeters, cellSize, out);
	}

	void
	WorldGrid::cellsBetween(WorldPoint point, float narrowerMeters, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out) const {
		out.clear();
		appendCellsNear(point, narrowerMeters, radiusMeters, cellSize, out);
	}

	void WorldGrid::appendCellsNear(
		WorldPoint point, std::optional<float> narrowerMeters, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out
	) const {
		const std::int64_t size = cellSize.nanometers();
		const WorldCell	   center = cell(point, cellSize);
		const CellBounds   bounds = cellBounds(center.sheet(), size);
		eachCellStepNear(point, narrowerMeters, radiusMeters, size, [&](const CellStep& step) {
			if (const std::optional<WorldCell> stepped = steppedCell(center, step, bounds)) {
				out.push_back(*stepped);
			}
		});
	}

	WorldGrid::CellBounds WorldGrid::cellBounds(Sheet sheet, std::int64_t cellNanometers) const {
		const SheetExtent reach = extent(sheet);
		return {
			.endColumn = floorDivide(reach.highX - 1, cellNanometers) + 1,
			.lowestRow = floorDivide(reach.lowY, cellNanometers),
			.endRow = floorDivide(reach.highY - 1, cellNanometers) + 1,
		};
	}

	std::optional<WorldCell> WorldGrid::steppedCell(WorldCell from, CellStep step, const CellBounds& bounds) {
		const std::int64_t column = floorModulo(from.column + step.columnSteps, bounds.endColumn);
		const std::int64_t row = from.row + step.rowSteps;
		if (row < bounds.lowestRow || row >= bounds.endRow) {
			return std::nullopt;
		}
		return WorldCell(from.sheet(), column, row);
	}

	WorldGrid::CellSpan WorldGrid::cellSpanCovering(WorldPoint low, glm::dvec2 sizeMeters, std::int64_t cellNanometers) const {
		if (!(sizeMeters.x >= 0.0 && sizeMeters.y >= 0.0)) {
			return {};
		}
		const std::int64_t sizeX = fromMeters(sizeMeters.x);
		const std::int64_t sizeY = fromMeters(sizeMeters.y);
		assert(sizeX <= frameReachNanometers() && sizeY <= frameReachNanometers() && "a box wider than a frame's reach");

		const WorldPoint::Nanometers place = low.nanometers();
		return {
			.lastColumnStep = floorDivide(floorModulo(place.x, cellNanometers) + sizeX, cellNanometers),
			.lastRowStep = floorDivide(floorModulo(place.y, cellNanometers) + sizeY, cellNanometers),
		};
	}

	std::vector<WorldCell> WorldGrid::cellsCovering(WorldPoint low, glm::dvec2 sizeMeters, CellSize cellSize) const {
		std::vector<WorldCell> result;
		eachCellCovering(low, sizeMeters, cellSize, [&result](WorldCell cell) {
			result.push_back(cell);
			return true;
		});
		return result;
	}

	std::vector<ChunkCoordinate> WorldGrid::chunksCovering(WorldPoint low, glm::dvec2 sizeMeters) const {
		const ChunkCoordinate		 first = low.chunk();
		const CellSpan				 span = cellSpanCovering(low, sizeMeters, kPerChunk);
		std::vector<ChunkCoordinate> result;
		for (std::int64_t row = 0; row <= span.lastRowStep; ++row) {
			for (std::int64_t column = 0; column <= span.lastColumnStep; ++column) {
				if (const std::optional<ChunkCoordinate> chunk = neighbor(first, static_cast<std::int32_t>(column), static_cast<std::int32_t>(row))) {
					result.push_back(*chunk);
				}
			}
		}
		return result;
	}

	WorldGrid::NoiseSpot WorldGrid::noiseSpot(WorldPoint point) const {
		const WorldPoint::Nanometers place = point.nanometers();
		return {.x = place.x, .y = place.y};
	}

	WorldGrid::NoiseSpot WorldGrid::noiseSpot(WorldCell cell, CellSize cellSize) const {
		return {.x = cell.column * cellSize.nanometers(), .y = cell.row * cellSize.nanometers()};
	}

	Lattice WorldGrid::lattice(double nominalCellMeters, std::int32_t closingMultiple) const {
		const std::int64_t nominal = fromMeters(nominalCellMeters);
		assert(nominal > 0 && closingMultiple > 0);
		const std::int64_t width = widthNanometers();
		return Lattice(nominal, width, worldgen::wrappedLatticeCount(width, nominal, closingMultiple));
	}

	worldgen::SheetMapping WorldGrid::sheetMapping(double planetRadiusMeters) const {
		return worldgen::SheetMapping::mainSheet(planetRadiusMeters, static_cast<double>(columns) * kChunkSize);
	}

	bool WorldGrid::leaves(WorldPoint point, glm::vec2 offsetMeters) const {
		return leaves(point, glm::dvec2(offsetMeters));
	}

	bool WorldGrid::leaves(WorldPoint point, glm::dvec2 offsetMeters) const {
		if (!std::isfinite(offsetMeters.x) || !std::isfinite(offsetMeters.y)) {
			return false;
		}
		const std::int64_t y = point.nanometers().y + fromMeters(offsetMeters.y);
		const SheetExtent			 bounds = extent(point.sheet());
		return y < bounds.lowY || y >= bounds.highY;
	}


} // namespace world

std::size_t std::hash<world::WorldCell>::operator()(const world::WorldCell& cell) const noexcept {
	std::uint64_t mixed = static_cast<std::uint64_t>(cell.column) * 0x9e3779b97f4a7c15ULL;
	mixed ^= static_cast<std::uint64_t>(cell.row) + 0x632be59bd9b4e019ULL + (mixed << 6) + (mixed >> 2);
	mixed ^= static_cast<std::uint64_t>(cell.sheetBits) << 56;
	mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ULL;
	mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebULL;
	return static_cast<std::size_t>(mixed ^ (mixed >> 31));
}
