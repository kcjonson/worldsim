#include "WorldGrid.h"

#include "world/coordinates/ExactFunctions.h"
#include "world/coordinates/Frame.h"
#include "world/coordinates/Nanometers.h"

#include <core/Int128.h>
#include <core/IntegerDivision.h>
#include <math/DeterministicMath.h>
#include <predicates/Predicates.h>
#include <worldgen/data/PhysicalConstants.h>
#include <worldgen/grid/WrappedLattice.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numbers>
#include <span>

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

		// 1 / (2 pi), which takes the main sheet's width to a cap's radius.
		constexpr double kPerTurn = 0.15915494309189533577;
		// How far a cap's ground runs on under the main sheet's edge (section 2.3).
		constexpr std::int64_t kCapMargin = 8 * kPerMeter;
		// The farthest apart two points on two sheets have an offset (section 3).
		constexpr double kLongestOffsetAcrossMeters = 16'000.0;

		bool isCap(Sheet sheet) {
			return sheet != Sheet::Main;
		}

		// The sheets that share a line with `sheet`.
		std::span<const Sheet> sheetsOverALine(Sheet sheet) {
			static constexpr std::array<Sheet, 2> kCaps{Sheet::North, Sheet::South};
			static constexpr std::array<Sheet, 1> kMain{Sheet::Main};
			return isCap(sheet) ? std::span<const Sheet>(kMain) : std::span<const Sheet>(kCaps);
		}

		double fromPole(std::int64_t x, std::int64_t y) {
			const double across = static_cast<double>(x);
			const double along = static_cast<double>(y);
			return std::sqrt(across * across + along * along);
		}

		bool withinOfPole(std::int64_t x, std::int64_t y, std::int64_t radius) {
			return geometry::Int128::product(x, x) + geometry::Int128::product(y, y) <= geometry::Int128::product(radius, radius);
		}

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
		  rows(rowsEachWay),
		  capRadius(static_cast<double>(widthNanometers()) * kPerTurn),
		  capRadiusFloor(static_cast<std::int64_t>(std::floor(capRadius))) {}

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
		assert(rowsEachWay > 0);
		const WorldGrid grid(columnsAround, rowsEachWay);
		assert(rowsEachWay + grid.homeReachNanometers() / kPerChunk <= kEncodingChunks);
		return grid;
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

	std::int64_t WorldGrid::homeReachNanometers() const {
		return frameReachNanometers() / kPerChunk * kPerChunk;
	}

	std::int64_t WorldGrid::lineNanometers() const {
		return static_cast<std::int64_t>(rows) * kPerChunk;
	}

	std::int64_t WorldGrid::openPastEdge(Sheet sheet) const {
		return isCap(sheet) ? homeReachNanometers() : 0;
	}

	SheetExtent WorldGrid::extent(Sheet sheet) const {
		if (isCap(sheet)) {
			const std::int64_t edge = (floorDivide(capRadiusFloor + kCapMargin, kPerChunk) + 1) * kPerChunk;
			return {.lowX = -edge, .highX = edge, .lowY = -edge, .highY = edge, .period = 0};
		}
		return {.lowX = 0, .highX = widthNanometers(), .lowY = -lineNanometers(), .highY = lineNanometers(), .period = widthNanometers()};
	}

	bool WorldGrid::capHoldsSquare(std::int64_t column, std::int64_t row, std::int64_t sizeNanometers) const {
		// The side of the square nearest the pole on each axis; a square that starts or ends at zero touches it.
		const auto nearest = [sizeNanometers](std::int64_t step) {
			return (step >= 0 ? step : step + 1) * sizeNanometers;
		};
		return withinOfPole(nearest(column), nearest(row), capRadiusFloor + kCapMargin);
	}

	bool WorldGrid::contains(ChunkCoordinate chunk) const {
		if (isCap(chunk.sheet())) {
			return capHoldsSquare(chunk.column(), chunk.row(), kPerChunk);
		}
		return chunk.row() >= -rows && chunk.row() < rows && chunk.column() >= 0 && chunk.column() < columns;
	}

	SheetTurn WorldGrid::turnToCap(Sheet cap, std::int64_t mainX) const {
		// The longitude, its whole quarter turns taken out in integers: the width is a multiple of 256 chunks.
		const std::int64_t					   quarter = widthNanometers() / 4;
		const std::int64_t					   quarters = floorDivide(mainX + quarter / 2, quarter);
		const exact::SineCosine				   rest = exact::sineCosine(static_cast<double>(mainX - quarters * quarter) / capRadius);
		const std::array<exact::SineCosine, 4> turned{{
			rest,
			{.sine = rest.cosine, .cosine = -rest.sine},
			{.sine = -rest.sine, .cosine = -rest.cosine},
			{.sine = -rest.cosine, .cosine = rest.sine},
		}};
		const exact::SineCosine&			   longitude = turned[static_cast<std::size_t>(floorModulo(quarters, 4))];
		const std::int64_t					   eastOfSeam = mainX > widthNanometers() / 2 ? mainX - widthNanometers() : mainX;
		const double						   way = cap == Sheet::North ? -1.0 : 1.0;
		return {.radians = way * static_cast<double>(eastOfSeam) / capRadius, .cosine = longitude.cosine, .sine = way * longitude.sine};
	}

	std::int64_t WorldGrid::mainXOf(WorldPoint onCap) const {
		// Longitude 0 runs toward +y on the north cap and -y on the south, and east is +x from there on both. The angle is
		// taken from the nearest quarter turn, which is a whole number of nanometres.
		const WorldPoint::Nanometers place = onCap.nanometers();
		const std::int64_t			 quarter = widthNanometers() / 4;
		const double				 east = static_cast<double>(place.x);
		const double				 towardZero = static_cast<double>(onCap.sheet() == Sheet::North ? place.y : -place.y);
		if (east == 0.0 && towardZero == 0.0) {
			return 0;
		}
		std::int64_t x = 0;
		if (std::abs(east) <= std::abs(towardZero)) {
			x = (towardZero > 0.0 ? 0 : 2 * quarter) + geometry::roundHalfUp(capRadius * exact::arctangent(east / towardZero));
		} else {
			x = (east > 0.0 ? quarter : 3 * quarter) + geometry::roundHalfUp(-capRadius * exact::arctangent(towardZero / east));
		}
		return floorModulo(x, widthNanometers());
	}

	std::optional<WorldPoint::Nanometers> WorldGrid::placeOn(Sheet sheet, WorldPoint point) const {
		const WorldPoint::Nanometers place = point.nanometers();
		if (sheet == point.sheet()) {
			return place;
		}
		if (isCap(sheet) && isCap(point.sheet())) {
			return std::nullopt;
		}
		if (isCap(sheet)) {
			const bool	 north = sheet == Sheet::North;
			const double pastLine = static_cast<double>(north ? -lineNanometers() - place.y : place.y - lineNanometers());
			const double radius = capRadius * exact::exponential(-pastLine / capRadius);
			// The turn's sine is the longitude's with the cap's sign, and longitude 0 runs the cap's way too.
			const SheetTurn turn = turnToCap(sheet, place.x);
			const double	eastSine = north ? -turn.sine : turn.sine;
			return WorldPoint::Nanometers{
				.x = geometry::roundHalfUp(radius * eastSine),
				.y = geometry::roundHalfUp(north ? radius * turn.cosine : -radius * turn.cosine),
			};
		}
		const double radius = fromPole(place.x, place.y);
		if (radius == 0.0) {
			return std::nullopt;
		}
		const double pastLine = capRadius * worldgen::naturalLog(radius / capRadius); // south of the northern line, north of the southern
		return WorldPoint::Nanometers{
			.x = mainXOf(point),
			.y = point.sheet() == Sheet::North ? -lineNanometers() + geometry::roundHalfUp(pastLine)
											   : lineNanometers() + geometry::roundHalfUp(-pastLine),
		};
	}

	std::optional<Crossing> WorldGrid::numberedOn(Sheet sheet, WorldPoint point) const {
		const std::optional<WorldPoint::Nanometers> place = placeOn(sheet, point);
		if (!place) {
			return std::nullopt;
		}
		const std::int64_t reach = homeReachNanometers();
		if (isCap(sheet) ? !withinOfPole(place->x, place->y, capRadiusFloor + reach) : std::abs(place->y) > lineNanometers() + reach) {
			return std::nullopt;
		}
		return Crossing{.point = WorldPoint::onSheet(*this, sheet, *place, reach), .turn = turnAt(point, sheet, *place)};
	}

	SheetTurn WorldGrid::turnAt(WorldPoint point, Sheet sheet, WorldPoint::Nanometers place) const {
		if (sheet == point.sheet()) {
			return {};
		}
		if (isCap(sheet)) {
			return turnToCap(sheet, point.nanometers().x);
		}
		const SheetTurn toCap = turnToCap(point.sheet(), place.x);
		return {.radians = -toCap.radians, .cosine = toCap.cosine, .sine = -toCap.sine};
	}

	Sheet WorldGrid::sheetAcross(WorldPoint point) const {
		if (isCap(point.sheet())) {
			return Sheet::Main;
		}
		return point.nanometers().y < 0 ? Sheet::North : Sheet::South;
	}

	Crossing WorldGrid::across(WorldPoint point) const {
		const std::optional<Crossing> crossing = numberedOn(sheetAcross(point), point);
		assert(crossing && "a point goes across no farther than a frame's reach past the line");
		return crossing.value_or(Crossing{.point = point, .turn = {}});
	}

	bool WorldGrid::isNative(WorldPoint point) const {
		const WorldPoint::Nanometers place = point.nanometers();
		if (isCap(point.sheet())) {
			return withinOfPole(place.x, place.y, capRadiusFloor);
		}
		return place.y >= -lineNanometers() && place.y < lineNanometers();
	}

	Crossing WorldGrid::nativeForm(WorldPoint point) const {
		if (isNative(point)) {
			return {.point = point, .turn = {}};
		}
		// Every place past an edge has its native form, however far past: a step along a cap's diagonal can end farther
		// over the line than across takes a point.
		const Sheet			   sheet = sheetAcross(point);
		WorldPoint::Nanometers place = placeOn(sheet, point).value(); // only a pole has none, and it is native
		const SheetTurn		   turn = turnAt(point, sheet, place);
		// Right at the line the rounding can leave the answer a few nanometres on the wrong side: it is moved in, so a
		// native point's own native form is itself.
		if (isCap(sheet)) {
			while (!withinOfPole(place.x, place.y, capRadiusFloor)) {
				std::int64_t& longer = std::abs(place.x) > std::abs(place.y) ? place.x : place.y;
				longer += longer > 0 ? -1 : 1;
			}
		} else {
			place.y = std::clamp(place.y, -lineNanometers(), lineNanometers() - 1);
		}
		return {.point = WorldPoint::onSheet(*this, sheet, place, 0), .turn = turn};
	}

	WorldPoint WorldGrid::native(WorldPoint point) const {
		return nativeForm(point).point;
	}

	Crossing WorldGrid::step(WorldPoint point, glm::dvec2 offsetMeters) const {
		return nativeForm(point.plus(*this, offsetMeters, homeReachNanometers()));
	}

	SheetTurn WorldGrid::northUpTurn(WorldPoint point) const {
		return isCap(point.sheet()) ? turnToCap(point.sheet(), mainXOf(point)) : SheetTurn{};
	}

	std::optional<glm::dvec2> WorldGrid::offsetAcross(WorldPoint from, WorldPoint to) const {
		const std::optional<Crossing> there = numberedOn(from.sheet(), to);
		if (!there) {
			return std::nullopt;
		}
		const WorldPoint::Nanometers gap = WorldPoint::difference(*this, from, there->point);
		const glm::dvec2			 meters(toMeters(gap.x), toMeters(gap.y));
		if (meters.x * meters.x + meters.y * meters.y > kLongestOffsetAcrossMeters * kLongestOffsetAcrossMeters) {
			return std::nullopt;
		}
		return meters;
	}

	double WorldGrid::globeDistanceMeters(WorldPoint a, WorldPoint b) const {
		// On a globe of radius 1 m, whose sheets are the planet's own: the local scale makes up the difference.
		constexpr double kUnitRadius = 1.0;
		const auto		 direction = [this](WorldPoint point) {
			  const WorldPoint::Nanometers place = point.nanometers();
			  const worldgen::Vec3d		   unit = sheetMapping(kUnitRadius, point.sheet()).toUnitVector(toMeters(place.x), toMeters(place.y));
			  return glm::dvec3(unit.x, unit.y, unit.z);
		};
		const glm::dvec3 first = direction(a);
		const glm::dvec3 second = direction(b);
		const glm::dvec3 across = glm::cross(first, second);
		const double	 angle = foundation::det_math::atan2(std::sqrt(glm::dot(across, across)), glm::dot(first, second));
		const glm::dvec3 between = first + second;
		const double	 length = std::sqrt(glm::dot(between, between));
		const double	 halfwaySine = length > 0.0 ? between.z / length : 0.0;
		return angle * kUnitRadius * sheetMapping(kUnitRadius).localScaleAtSine(halfwaySine);
	}

	std::optional<ChunkCoordinate> WorldGrid::neighbor(ChunkCoordinate chunk, std::int32_t columnSteps, std::int32_t rowSteps) const {
		const std::int64_t stepped = static_cast<std::int64_t>(chunk.column()) + columnSteps;
		const std::int64_t column = isCap(chunk.sheet()) ? stepped : floorModulo(stepped, columns);
		const std::int64_t row = static_cast<std::int64_t>(chunk.row()) + rowSteps;
		if (row < INT32_MIN || row > INT32_MAX || column < INT32_MIN || column > INT32_MAX) {
			return std::nullopt;
		}
		const ChunkCoordinate result(chunk.sheet(), static_cast<std::int32_t>(column), static_cast<std::int32_t>(row));
		if (!contains(result)) {
			return std::nullopt;
		}
		return result;
	}

	ChunkCoordinate WorldGrid::marginNeighbor(ChunkCoordinate chunk, std::int32_t columnSteps, std::int32_t rowSteps) const {
		const std::int64_t stepped = static_cast<std::int64_t>(chunk.column()) + columnSteps;
		const std::int64_t column = isCap(chunk.sheet()) ? stepped : floorModulo(stepped, columns);
		return {chunk.sheet(), static_cast<std::int32_t>(column), chunk.row() + rowSteps};
	}

	std::int32_t WorldGrid::chebyshevDistance(ChunkCoordinate from, ChunkCoordinate to) const {
		if (from.sheet() != to.sheet()) {
			return std::numeric_limits<std::int32_t>::max();
		}
		std::int64_t columnSteps = std::abs(static_cast<std::int64_t>(to.column()) - from.column());
		if (from.sheet() == Sheet::Main) {
			columnSteps %= columns;
			columnSteps = std::min<std::int64_t>(columnSteps, columns - columnSteps);
		}
		const std::int64_t rowSteps = std::abs(static_cast<std::int64_t>(to.row()) - from.row());
		return static_cast<std::int32_t>(std::min<std::int64_t>(std::max(columnSteps, rowSteps), std::numeric_limits<std::int32_t>::max()));
	}

	template <typename Visit>
	void WorldGrid::eachCellStepNear(const Disc& disc, std::int64_t cellNanometers, Visit&& visit) const {
		const std::int64_t			 radius = disc.radiusNanometers;
		const WorldPoint::Nanometers place = disc.center.nanometers();
		const std::int64_t			 insideX = floorModulo(place.x, cellNanometers);
		const std::int64_t			 insideY = floorModulo(place.y, cellNanometers);
		const std::int64_t			 stepsEachWay = radius / cellNanometers + 1;
		// A circle that reaches right round the sheet, as one over a pole does taken across, names each column once.
		const std::int64_t around =
			isCap(disc.center.sheet()) ? std::numeric_limits<std::int64_t>::max() : widthNanometers() / cellNanometers;
		const std::int64_t			 firstColumnStep = std::max(-stepsEachWay, -(around / 2));
		const std::int64_t			 lastColumnStep = std::min(stepsEachWay, (around - 1) / 2);
		const geometry::Int128		 radiusSquared = geometry::Int128::product(radius, radius);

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
			const std::int64_t gapY = nearestGap(rowStep, insideY);
			for (std::int64_t columnStep = firstColumnStep; columnStep <= lastColumnStep; ++columnStep) {
				const std::int64_t gapX = nearestGap(columnStep, insideX);
				if (geometry::Int128::product(gapX, gapX) + geometry::Int128::product(gapY, gapY) <= radiusSquared) {
					visit(CellStep{.columnSteps = columnStep, .rowSteps = rowStep});
				}
			}
		}
	}

	std::optional<WorldGrid::Disc> WorldGrid::overTheLine(const Disc& disc, Sheet far) const {
		// Taking a circle across stretches it unevenly. The farthest its rim comes from its centre, taken across, is the
		// straight way toward the larger side: with q the centre's distance from the pole on the cap, q (e^(r / rho) - 1)
		// going to a cap, and -rho ln(1 - r / q) coming from one.
		constexpr double			 kRounding = 1'000.0; // nanometres, well past what the doubles below lose
		const double				 radius = static_cast<double>(disc.radiusNanometers);
		const WorldPoint::Nanometers place = disc.center.nanometers();
		WorldPoint::Nanometers		 center;
		double						 farRadius = 0.0;
		if (isCap(far)) {
			const std::int64_t shortOfLine = far == Sheet::North ? place.y + lineNanometers() : lineNanometers() - place.y;
			if (shortOfLine > disc.radiusNanometers) {
				return std::nullopt;
			}
			center = placeOn(far, disc.center).value();
			farRadius = fromPole(center.x, center.y) * (exact::exponential(radius / capRadius) - 1.0);
		} else {
			const double centerFromPole = fromPole(place.x, place.y);
			if (centerFromPole + radius + kRounding < capRadius) {
				return std::nullopt;
			}
			if (radius < 0.95 * centerFromPole) {
				center = placeOn(far, disc.center).value();
				farRadius = -capRadius * worldgen::naturalLog(1.0 - radius / centerFromPole);
			} else {
				// Over the pole, or all but: every longitude, from the line to as deep as the circle's farthest place.
				const double depth = capRadius * worldgen::naturalLog(std::max(1.0, (centerFromPole + radius) / capRadius));
				const double halfAround = static_cast<double>(widthNanometers()) / 2.0;
				center = {.x = mainXOf(disc.center), .y = disc.center.sheet() == Sheet::North ? -lineNanometers() : lineNanometers()};
				farRadius = std::sqrt(halfAround * halfAround + depth * depth);
			}
		}
		return Disc{
			.center = WorldPoint::onSheet(*this, far, center, widthNanometers()),
			.radiusNanometers = static_cast<std::int64_t>(std::ceil(farRadius + kRounding)),
		};
	}

	void WorldGrid::appendChunksNear(const Disc& disc, std::vector<ChunkCoordinate>& out) const {
		const ChunkCoordinate center = disc.center.chunk();
		eachCellStepNear(disc, kPerChunk, [&](const CellStep& step) {
			const std::optional<ChunkCoordinate> chunk =
				neighbor(center, static_cast<std::int32_t>(step.columnSteps), static_cast<std::int32_t>(step.rowSteps));
			if (chunk) {
				out.push_back(*chunk);
			}
		});
	}

	void WorldGrid::chunksNear(WorldPoint point, float radiusMeters, std::vector<ChunkCoordinate>& out) const {
		assert(radiusMeters >= 0.0F && fromMeters(radiusMeters) <= frameReachNanometers() && "a search wider than a frame's reach");
		out.clear();
		const Disc disc{.center = point, .radiusNanometers = fromMeters(radiusMeters)};
		appendChunksNear(disc, out);
		for (const Sheet far : sheetsOverALine(point.sheet())) {
			if (const std::optional<Disc> there = overTheLine(disc, far)) {
				appendChunksNear(*there, out);
			}
		}
	}

	std::vector<ChunkCoordinate> WorldGrid::chunksCovering(const PointRing& ring) const {
		std::vector<ChunkCoordinate> result;
		if (ring.empty()) {
			return result;
		}
		appendChunksTouching(ring, result);
		for (const Sheet far : sheetsOverALine(ring.front().sheet())) {
			// A ring reaches no farther over a line than its corners: the main sheet's side is a band, and a cap a disc.
			const bool reachesOver = std::ranges::any_of(ring, [&](WorldPoint corner) {
				const std::int64_t y = corner.nanometers().y;
				return isCap(far) ? (far == Sheet::North ? y <= -lineNanometers() : y >= lineNanometers()) : !isNative(corner);
			});
			if (!reachesOver) {
				continue;
			}
			PointRing there;
			there.reserve(ring.size());
			for (const WorldPoint corner : ring) {
				if (const std::optional<Crossing> crossing = numberedOn(far, corner)) {
					there.push_back(crossing->point);
				}
			}
			assert(there.size() == ring.size() && "a ring over a line stays within a frame's reach of it");
			appendChunksTouching(there, result);
		}
		return result;
	}

	void WorldGrid::appendChunksTouching(const PointRing& ring, std::vector<ChunkCoordinate>& out) const {
		const Frame			 frame = Frame::atHome(ring.front());
		const geometry::Ring local = frame.millimeters(ring);

		geometry::Vec2i64 lowest = local.front();
		geometry::Vec2i64 highest = local.front();
		for (const geometry::Vec2i64& vertex : local) {
			lowest = {std::min(lowest.x, vertex.x), std::min(lowest.y, vertex.y)};
			highest = {std::max(highest.x, vertex.x), std::max(highest.y, vertex.y)};
		}

		const ChunkCoordinate anchor = ring.front().chunk();
		for (std::int64_t row = floorDivide(lowest.y, kChunkMillimeters); row <= floorDivide(highest.y, kChunkMillimeters); ++row) {
			for (std::int64_t column = floorDivide(lowest.x, kChunkMillimeters); column <= floorDivide(highest.x, kChunkMillimeters);
				 ++column) {
				if (!squareTouchesRing(local, {column * kChunkMillimeters, row * kChunkMillimeters}, kChunkMillimeters)) {
					continue;
				}
				const std::optional<ChunkCoordinate> chunk =
					neighbor(anchor, static_cast<std::int32_t>(column), static_cast<std::int32_t>(row));
				if (chunk) {
					out.push_back(*chunk);
				}
			}
		}
	}

	WorldCell WorldGrid::cell(WorldPoint point, CellSize cellSize) const {
		const WorldPoint::Nanometers place = point.nanometers();
		return {
			.sheet = point.sheet(),
			.column = floorDivide(place.x, cellSize.nanometers()),
			.row = floorDivide(place.y, cellSize.nanometers()),
		};
	}

	void WorldGrid::appendCellsNear(const Disc& disc, CellSize cellSize, std::vector<WorldCell>& out) const {
		const std::int64_t size = cellSize.nanometers();
		const WorldCell	   center = cell(disc.center, cellSize);
		eachCellStepNear(disc, size, [&](const CellStep& step) {
			if (const std::optional<WorldCell> stepped = steppedCell(center, step, size)) {
				out.push_back(*stepped);
			}
		});
	}

	void WorldGrid::cellsNear(WorldPoint point, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out) const {
		assert(radiusMeters >= 0.0F && fromMeters(radiusMeters) <= frameReachNanometers() && "a search wider than a frame's reach");
		out.clear();
		const Disc disc{.center = point, .radiusNanometers = fromMeters(radiusMeters)};
		appendCellsNear(disc, cellSize, out);
		for (const Sheet far : sheetsOverALine(point.sheet())) {
			if (const std::optional<Disc> there = overTheLine(disc, far)) {
				appendCellsNear(*there, cellSize, out);
			}
		}
	}

	std::optional<WorldCell> WorldGrid::steppedCell(WorldCell from, CellStep step, std::int64_t cellNanometers) const {
		if (isCap(from.sheet)) {
			const WorldCell stepped{.sheet = from.sheet, .column = from.column + step.columnSteps, .row = from.row + step.rowSteps};
			return capHoldsSquare(stepped.column, stepped.row, cellNanometers) ? std::optional(stepped) : std::nullopt;
		}
		const SheetExtent  bounds = extent(from.sheet);
		const std::int64_t endColumn = floorDivide(bounds.highX - 1, cellNanometers) + 1;
		const std::int64_t lowestRow = floorDivide(bounds.lowY, cellNanometers);
		const std::int64_t endRow = floorDivide(bounds.highY - 1, cellNanometers) + 1;
		const std::int64_t column = floorModulo(from.column + step.columnSteps, endColumn);
		const std::int64_t row = from.row + step.rowSteps;
		if (row < lowestRow || row >= endRow) {
			return std::nullopt;
		}
		return WorldCell{.sheet = from.sheet, .column = column, .row = row};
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

	Lattice WorldGrid::lattice(double nominalCellMeters, std::int32_t closingMultiple) const {
		const std::int64_t nominal = fromMeters(nominalCellMeters);
		assert(nominal > 0 && closingMultiple > 0);
		const std::int64_t width = widthNanometers();
		return Lattice(nominal, width, worldgen::wrappedLatticeCount(width, nominal, closingMultiple));
	}

	worldgen::SheetMapping WorldGrid::sheetMapping(double planetRadiusMeters, Sheet sheet) const {
		const worldgen::SheetMapping main =
			worldgen::SheetMapping::mainSheet(planetRadiusMeters, static_cast<double>(columns) * kChunkSize);
		switch (sheet) {
			case Sheet::North:
				return main.northCap();
			case Sheet::South:
				return main.southCap();
			case Sheet::Main:
				break;
		}
		return main;
	}

	bool WorldGrid::leaves(WorldPoint point, glm::vec2 offsetMeters) const {
		return leaves(point, glm::dvec2(offsetMeters));
	}

	bool WorldGrid::leaves(WorldPoint point, glm::dvec2 offsetMeters) const {
		if (!std::isfinite(offsetMeters.x) || !std::isfinite(offsetMeters.y)) {
			return false;
		}
		const WorldPoint::Nanometers place = point.nanometers();
		const std::int64_t			 y = place.y + fromMeters(offsetMeters.y);
		if (isCap(point.sheet())) {
			return !withinOfPole(place.x + fromMeters(offsetMeters.x), y, capRadiusFloor);
		}
		return y < -lineNanometers() || y >= lineNanometers();
	}

} // namespace world

std::size_t std::hash<world::WorldCell>::operator()(const world::WorldCell& cell) const noexcept {
	std::uint64_t mixed = static_cast<std::uint64_t>(cell.column) * 0x9e3779b97f4a7c15ULL;
	mixed ^= static_cast<std::uint64_t>(cell.row) + 0x632be59bd9b4e019ULL + (mixed << 6) + (mixed >> 2);
	mixed ^= static_cast<std::uint64_t>(cell.sheet) << 56;
	mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ULL;
	mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebULL;
	return static_cast<std::size_t>(mixed ^ (mixed >> 31));
}
