#include "WorldPoint.h"

#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldGrid.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace world {

	namespace {

		using namespace nanometers;

		constexpr int			kSheetShift = 62;
		constexpr std::uint64_t kDistanceMask = (std::uint64_t{1} << kSheetShift) - 1;
		constexpr std::uint64_t kNowhere = std::uint64_t{3} << kSheetShift; // a sheet there isn't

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

	WorldPoint::WorldPoint()
		: yNanometers(static_cast<std::int64_t>(kNowhere)) {}

	WorldPoint::WorldPoint(ChunkCoordinate chunk, glm::dvec2 metersFromCorner)
		: WorldPoint(fromCorner(chunk, metersFromCorner)) {}

	WorldPoint WorldPoint::fromCorner(ChunkCoordinate chunk, glm::dvec2 meters) {
		return fromCorner(WorldGrid::active(), chunk, meters);
	}

	WorldPoint WorldPoint::fromCorner(const WorldGrid& grid, ChunkCoordinate chunk, glm::dvec2 meters) {
		return onSheet(
			grid,
			chunk.sheet(),
			{
				.x = chunk.column() * kPerChunk + fromMeters(meters.x),
				.y = chunk.row() * kPerChunk + fromMeters(meters.y),
			}
		);
	}

	WorldPoint WorldPoint::fromMillimeters(Sheet sheet, geometry::Vec2i64 sheetMillimeters) {
		constexpr std::int64_t kMillimeterLimit = kEncodingLimit / kPerMillimeter;
		assert(std::abs(sheetMillimeters.x) < kMillimeterLimit && std::abs(sheetMillimeters.y) < kMillimeterLimit);
		const std::int64_t x = std::clamp(sheetMillimeters.x, -kMillimeterLimit, kMillimeterLimit);
		const std::int64_t y = std::clamp(sheetMillimeters.y, -kMillimeterLimit, kMillimeterLimit);
		return onSheet(sheet, {.x = x * kPerMillimeter, .y = y * kPerMillimeter});
	}

	WorldPoint WorldPoint::onSheet(Sheet sheet, Nanometers place) {
		return onSheet(WorldGrid::active(), sheet, place);
	}

	WorldPoint WorldPoint::onSheet(const WorldGrid& grid, Sheet sheet, Nanometers place) {
		const SheetExtent extent = grid.extent(sheet);
		WorldPoint		  point;
		point.xNanometers = floorModulo(place.x, extent.highX);
		point.yNanometers = packSheetIntoY(sheet, std::clamp(place.y, extent.lowY, extent.highY - 1));
		return point;
	}

	WorldPoint::Nanometers WorldPoint::difference(WorldPoint from, WorldPoint to) {
		return difference(WorldGrid::active(), from, to);
	}

	WorldPoint::Nanometers WorldPoint::difference(const WorldGrid& grid, WorldPoint from, WorldPoint to) {
		assert(from.isSomewhere() && to.isSomewhere() && "a point that is nowhere was measured");
		assert(from.sheet() == to.sheet() && "crossing sheets needs WorldGrid::across, which arrives with the caps");
		const Nanometers  start = from.nanometers();
		const Nanometers  end = to.nanometers();
		Nanometers		  gap{.x = end.x - start.x, .y = end.y - start.y};
		const SheetExtent extent = grid.extent(from.sheet());
		const std::int64_t width = extent.highX;
		if (gap.x > width / 2) {
			gap.x -= width;
		} else if (gap.x <= -width / 2) {
			gap.x += width;
		}
		return gap;
	}

	WorldPoint::Nanometers WorldPoint::nanometers() const {
		return {
			.x = xNanometers,
			.y = static_cast<std::int64_t>(static_cast<std::uint64_t>(yNanometers) << (64 - kSheetShift)) >> (64 - kSheetShift),
		};
	}

	WorldPoint WorldPoint::shifted(Nanometers step) const {
		const Nanometers place = nanometers();
		return onSheet(sheet(), {.x = place.x + step.x, .y = place.y + step.y});
	}

	bool WorldPoint::isSomewhere() const {
		return static_cast<std::uint64_t>(yNanometers) != kNowhere;
	}

	Sheet WorldPoint::sheet() const {
		if (!isSomewhere()) {
			return Sheet::Main;
		}
		return static_cast<Sheet>(static_cast<std::uint64_t>(yNanometers) >> kSheetShift);
	}

	ChunkCoordinate WorldPoint::chunk() const {
		assert(isSomewhere() && "nowhere is in no chunk");
		const Nanometers place = nanometers();
		return {sheet(), static_cast<std::int32_t>(floorDivide(place.x, kPerChunk)), static_cast<std::int32_t>(floorDivide(place.y, kPerChunk))};
	}

	glm::dvec2 WorldPoint::metersFromCorner() const {
		assert(isSomewhere() && "nowhere is in no chunk");
		const Nanometers place = nanometers();
		return {toMeters(floorModulo(place.x, kPerChunk)), toMeters(floorModulo(place.y, kPerChunk))};
	}

	geometry::Vec2i64 WorldPoint::millimeters() const {
		assert(isSomewhere() && "nowhere has no millimetres");
		const Nanometers  place = nanometers();
		const SheetExtent extent = WorldGrid::active().extent(sheet());
		// x is reduced in nanometres, and one within half a millimetre below the width rounds up onto it: reduced
		// again, it is the seam's column 0.
		const std::int64_t x = toMillimeters(place.x);
		return {floorModulo(x, extent.highX / kPerMillimeter), toMillimeters(place.y)};
	}

	bool WorldPoint::onMillimeterLattice() const {
		const Nanometers place = nanometers();
		return place.x % kPerMillimeter == 0 && place.y % kPerMillimeter == 0;
	}

	glm::dvec2 offsetExact(WorldPoint from, WorldPoint to) {
		const WorldPoint::Nanometers gap = WorldPoint::difference(from, to);
		return {toMeters(gap.x), toMeters(gap.y)};
	}

	glm::vec2 offset(WorldPoint from, WorldPoint to) {
		const glm::dvec2 exact = offsetExact(from, to);
		return {static_cast<float>(exact.x), static_cast<float>(exact.y)};
	}

	double distanceMeters(WorldPoint a, WorldPoint b) {
		const glm::dvec2 gap = offsetExact(a, b);
		return std::sqrt(gap.x * gap.x + gap.y * gap.y);
	}

	glm::dvec2 directionTo(WorldPoint from, WorldPoint to) {
		const glm::dvec2 gap = offsetExact(from, to);
		const double	 meters = std::hypot(gap.x, gap.y);
		return meters > 0.0 ? gap / meters : glm::dvec2(0.0);
	}

	WorldPoint operator+(WorldPoint point, glm::vec2 offsetMeters) {
		return point + glm::dvec2(offsetMeters);
	}

	WorldPoint operator+(WorldPoint point, glm::dvec2 offsetMeters) {
		if (!std::isfinite(offsetMeters.x) || !std::isfinite(offsetMeters.y)) {
			assert(false && "a non-finite offset added to a world point");
			return point;
		}
		return point.shifted({.x = fromMeters(offsetMeters.x), .y = fromMeters(offsetMeters.y)});
	}

	WorldPoint lerp(WorldPoint a, WorldPoint b, double t) {
		if (t == 0.0) {
			return a;
		}
		if (t == 1.0) {
			return b;
		}
		const WorldPoint::Nanometers gap = WorldPoint::difference(a, b);
		return a.shifted({
			.x = geometry::roundHalfUp(static_cast<double>(gap.x) * t),
			.y = geometry::roundHalfUp(static_cast<double>(gap.y) * t),
		});
	}

} // namespace world

std::size_t std::hash<world::WorldPoint>::operator()(const world::WorldPoint& point) const noexcept {
	const std::uint64_t x = static_cast<std::uint64_t>(point.xNanometers);
	const std::uint64_t y = static_cast<std::uint64_t>(point.yNanometers);
	return static_cast<std::size_t>(world::mixBits(x ^ world::mixBits(y + 0x9e3779b97f4a7c15ULL)));
}
