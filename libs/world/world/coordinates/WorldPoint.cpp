#include "WorldPoint.h"

#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldGrid.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <optional>

namespace world {

	namespace {

		using namespace nanometers;

		constexpr int			kSheetShift = 62;
		constexpr std::uint64_t kDistanceMask = (std::uint64_t{1} << kSheetShift) - 1;

		std::int64_t packSheetIntoY(Sheet sheet, std::int64_t yNanometers) {
			const std::uint64_t sheetBits = static_cast<std::uint64_t>(sheet) << kSheetShift;
			return static_cast<std::int64_t>(sheetBits | (static_cast<std::uint64_t>(yNanometers) & kDistanceMask));
		}

		std::uint64_t mixBits(std::uint64_t value) {
			value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
			value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
			return value ^ (value >> 31);
		}

	} // namespace

	WorldPoint::WorldPoint() = default;

	WorldPoint::WorldPoint(ChunkCoordinate chunk, glm::dvec2 metersInChunk)
		: WorldPoint(WorldGrid::active(), chunk, metersInChunk) {}

	WorldPoint::WorldPoint(const WorldGrid& grid, ChunkCoordinate chunk, glm::dvec2 metersInChunk)
		: WorldPoint(onSheet(
			  grid,
			  chunk.sheet(),
			  {
				  .x = chunk.column() * kPerChunk + fromMeters(metersInChunk.x),
				  .y = chunk.row() * kPerChunk + fromMeters(metersInChunk.y),
			  },
			  grid.openPastEdge(chunk.sheet())
		  )) {}

	WorldPoint WorldPoint::fromMillimeters(Sheet sheet, geometry::Vec2i64 sheetMillimeters) {
		constexpr std::int64_t kMillimeterLimit = kEncodingLimit / kPerMillimeter;
		assert(std::abs(sheetMillimeters.x) < kMillimeterLimit && std::abs(sheetMillimeters.y) < kMillimeterLimit);
		const std::int64_t x = std::clamp(sheetMillimeters.x, -kMillimeterLimit, kMillimeterLimit);
		const std::int64_t y = std::clamp(sheetMillimeters.y, -kMillimeterLimit, kMillimeterLimit);
		const WorldGrid&   grid = WorldGrid::active();
		return onSheet(grid, sheet, {.x = x * kPerMillimeter, .y = y * kPerMillimeter}, grid.openPastEdge(sheet));
	}

	WorldPoint WorldPoint::onSheet(const WorldGrid& grid, Sheet sheet, Nanometers place, std::int64_t pastEdgeNanometers) {
		const SheetExtent extent = grid.extent(sheet);
		WorldPoint		  point;
		point.xNanometers = extent.period != 0
								? floorModulo(place.x, extent.period)
								: std::clamp(place.x, extent.lowX - pastEdgeNanometers, extent.highX + pastEdgeNanometers - 1);
		point.yNanometers =
			packSheetIntoY(sheet, std::clamp(place.y, extent.lowY - pastEdgeNanometers, extent.highY + pastEdgeNanometers - 1));
		return point;
	}

	WorldPoint::Nanometers WorldPoint::difference(const WorldGrid& grid, WorldPoint from, WorldPoint to) {
		assert(from.sheet() == to.sheet() && "a point of another sheet is taken across first");
		const Nanometers start = from.nanometers();
		const Nanometers end = to.nanometers();
		Nanometers		 gap{.x = end.x - start.x, .y = end.y - start.y};
		if (from.sheet() == Sheet::Main) {
			const std::int64_t width = grid.widthNanometers();
			if (gap.x > width / 2) {
				gap.x -= width;
			} else if (gap.x <= -width / 2) {
				gap.x += width;
			}
		}
		return gap;
	}

	WorldPoint::Nanometers WorldPoint::nanometers() const {
		return {
			.x = xNanometers,
			.y = static_cast<std::int64_t>(static_cast<std::uint64_t>(yNanometers) << (64 - kSheetShift)) >> (64 - kSheetShift),
		};
	}

	WorldPoint WorldPoint::shifted(const WorldGrid& grid, Nanometers step, std::int64_t pastEdgeNanometers) const {
		const Nanometers place = nanometers();
		return onSheet(grid, sheet(), {.x = place.x + step.x, .y = place.y + step.y}, pastEdgeNanometers);
	}

	WorldPoint WorldPoint::plus(const WorldGrid& grid, glm::dvec2 offsetMeters, std::int64_t pastEdgeNanometers) const {
		if (!std::isfinite(offsetMeters.x) || !std::isfinite(offsetMeters.y)) {
			assert(false && "a non-finite offset added to a world point");
			return *this;
		}
		return shifted(grid, {.x = fromMeters(offsetMeters.x), .y = fromMeters(offsetMeters.y)}, pastEdgeNanometers);
	}

	Sheet WorldPoint::sheet() const {
		return static_cast<Sheet>(static_cast<std::uint64_t>(yNanometers) >> kSheetShift);
	}

	ChunkCoordinate WorldPoint::chunk() const {
		const Nanometers place = nanometers();
		return {sheet(), static_cast<std::int32_t>(floorDivide(place.x, kPerChunk)), static_cast<std::int32_t>(floorDivide(place.y, kPerChunk))};
	}

	glm::dvec2 WorldPoint::metersInChunk() const {
		const Nanometers place = nanometers();
		return {toMeters(floorModulo(place.x, kPerChunk)), toMeters(floorModulo(place.y, kPerChunk))};
	}

	geometry::Vec2i64 WorldPoint::millimeters() const {
		const Nanometers  place = nanometers();
		const SheetExtent extent = WorldGrid::active().extent(sheet());
		// x is reduced in nanometres, and one within half a millimetre below the width rounds up onto it: reduced
		// again, it is the seam's column 0.
		const std::int64_t x = toMillimeters(place.x);
		return {extent.period != 0 ? floorModulo(x, extent.period / kPerMillimeter) : x, toMillimeters(place.y)};
	}

	bool WorldPoint::onMillimeterLattice() const {
		const Nanometers place = nanometers();
		return place.x % kPerMillimeter == 0 && place.y % kPerMillimeter == 0;
	}

	glm::dvec2 offsetExact(WorldPoint from, WorldPoint to) {
		const WorldGrid& grid = WorldGrid::active();
		if (from.sheet() != to.sheet()) {
			const std::optional<glm::dvec2> across = grid.offsetAcross(from, to);
			assert(across && "an offset between two sheets is for things within 16 km");
			return across.value_or(glm::dvec2(std::numeric_limits<double>::infinity()));
		}
		const WorldPoint::Nanometers gap = WorldPoint::difference(grid, from, to);
		return {toMeters(gap.x), toMeters(gap.y)};
	}

	glm::vec2 offset(WorldPoint from, WorldPoint to) {
		const glm::dvec2 exact = offsetExact(from, to);
		return {static_cast<float>(exact.x), static_cast<float>(exact.y)};
	}

	double distanceMeters(WorldPoint a, WorldPoint b) {
		const WorldGrid&				grid = WorldGrid::active();
		const std::optional<glm::dvec2> offset = a.sheet() == b.sheet() ? offsetExact(a, b) : grid.offsetAcross(a, b);
		if (!offset) {
			return grid.globeDistanceMeters(a, b);
		}
		const glm::dvec2 gap = *offset;
		return std::sqrt(gap.x * gap.x + gap.y * gap.y);
	}

	WorldPoint operator+(WorldPoint point, glm::vec2 offsetMeters) {
		return point + glm::dvec2(offsetMeters);
	}

	WorldPoint operator+(WorldPoint point, glm::dvec2 offsetMeters) {
		const WorldGrid& grid = WorldGrid::active();
		return point.plus(grid, offsetMeters, grid.isNative(point) ? grid.openPastEdge(point.sheet()) : grid.homeReachNanometers());
	}

	WorldPoint lerp(WorldPoint a, WorldPoint b, double t) {
		if (t == 0.0) {
			return a;
		}
		if (t == 1.0) {
			return b;
		}
		const WorldGrid&			  grid = WorldGrid::active();
		const std::optional<Crossing> end = grid.numberedOn(a.sheet(), b);
		assert(end && "a place between two sheets is asked for near their line");
		if (!end) {
			return a;
		}
		const WorldPoint::Nanometers gap = WorldPoint::difference(grid, a, end->point);
		return a.shifted(
			grid,
			{
				.x = geometry::roundHalfUp(static_cast<double>(gap.x) * t),
				.y = geometry::roundHalfUp(static_cast<double>(gap.y) * t),
			},
			grid.homeReachNanometers()
		);
	}

} // namespace world

std::size_t std::hash<world::WorldPoint>::operator()(const world::WorldPoint& point) const noexcept {
	const std::uint64_t x = static_cast<std::uint64_t>(point.xNanometers);
	const std::uint64_t y = static_cast<std::uint64_t>(point.yNanometers);
	return static_cast<std::size_t>(world::mixBits(x ^ world::mixBits(y + 0x9e3779b97f4a7c15ULL)));
}
