#include "WorldGrid.h"

#include "world/globe/ChunksNear.h"
#include "world/globe/GroundChunks.h"

#include <worldgen/data/PhysicalConstants.h>

#include <glm/common.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>

namespace world {

	using geometry::globe::Frame;
	using geometry::globe::Place;

	namespace {

		const WorldGrid* activeGrid = nullptr;

		// A millimetre cell on ten Earths fits.
		static_assert(geometry::globe::kLargestPlanetRadiusMillimeters < (std::int64_t{1} << (WorldCell::kAxisBits - 1)));

		std::vector<ChunkCoordinate> namesOf(const std::vector<globe::ChunkNear>& near) {
			std::vector<ChunkCoordinate> out;
			out.reserve(near.size());
			std::ranges::transform(near, std::back_inserter(out), &globe::ChunkNear::name);
			std::ranges::sort(out);
			return out;
		}

		// A band's side follows its meridian to half a mesh point, which is about half a metre, and its rows are a metre apart.
		constexpr double kSideMeters = 1.0;

	} // namespace

	struct WorldGrid::Chunks {
		explicit Chunks(const geometry::globe::Planet& planet)
			: chunks(planet),
			  borders(chunks) {}

		globe::GroundChunks chunks;
		globe::ChunkBorders borders;
	};

	WorldGrid::WorldGrid(const geometry::globe::Planet& planet)
		: ground(planet),
		  radius(static_cast<double>(planet.radiusMillimeters()) * 1e-3),
		  shared(std::make_shared<Chunks>(planet)) {}

	std::optional<WorldGrid> WorldGrid::planet(double radiusMeters) {
		constexpr double kSmallest = 0.1 * worldgen::kEarthRadiusMeters;
		constexpr double kLargest = 10.0 * worldgen::kEarthRadiusMeters;
		if (!(radiusMeters >= kSmallest && radiusMeters <= kLargest)) {
			return std::nullopt;
		}
		return WorldGrid(geometry::globe::Planet::ofRadiusMeters(radiusMeters));
	}

	WorldGrid::Scope::Scope(const WorldGrid& grid)
		: installed(grid),
		  previous(activeGrid) {
		activeGrid = &installed;
	}

	WorldGrid::Scope::~Scope() {
		assert(activeGrid == &installed && "a scope ended before one that began after it");
		activeGrid = previous;
	}

	const WorldGrid& WorldGrid::active() {
		assert(activeGrid != nullptr && "no world grid is installed");
		return *activeGrid;
	}

	bool WorldGrid::hasActive() {
		return activeGrid != nullptr;
	}

	const globe::GroundChunks& WorldGrid::chunks() const {
		return shared->chunks;
	}

	globe::ChunkBorders& WorldGrid::borders() const {
		return shared->borders;
	}

	bool WorldGrid::contains(ChunkCoordinate chunk) const {
		return chunk.band >= chunks().firstBand() && chunk.band <= chunks().lastBand() && chunk.number >= 0 &&
			   chunk.number < chunks().chunksIn(chunk.band);
	}

	std::optional<ChunkCoordinate> WorldGrid::chunkNamed(std::int32_t band, std::int32_t number) const {
		const ChunkCoordinate chunk{.band = band, .number = number};
		return contains(chunk) ? std::optional(chunk) : std::nullopt;
	}

	ChunkCoordinate WorldGrid::chunkAt(const WorldPoint& point) const {
		return chunks().chunkAt(point.place());
	}

	Frame WorldGrid::chunkFrame(ChunkCoordinate chunk) const {
		return borders().frame(chunk);
	}

	glm::dvec2 WorldGrid::metersFromMiddle(ChunkCoordinate chunk, const WorldPoint& point) const {
		return chunkFrame(chunk).toMeters(point.place());
	}

	PointRing WorldGrid::outline(ChunkCoordinate chunk) const {
		globe::ChunkBorders::Reading reading(borders());
		PointRing					 out;
		for (const glm::dvec3& corner : reading.of(chunk).corners) {
			out.emplace_back(placeToward(ground, corner));
		}
		return out;
	}

	std::vector<ChunkCoordinate> WorldGrid::neighbors(ChunkCoordinate chunk) const {
		return globe::ChunkBorders::Reading(borders()).of(chunk).neighbours;
	}

	std::vector<ChunkPiece> WorldGrid::pieces(ChunkCoordinate chunk, double aboutMeters) const {
		const globe::GroundMesh& mesh = chunks().mesh();
		const auto				 latitudeOf = [&](std::int64_t row) {
			  const glm::dvec3 spot = mesh.row(row).spot(0);
			  return std::atan2(spot.z, std::hypot(spot.x, spot.y));
		};
		const double	lap = 2.0 * std::numbers::pi / chunks().chunksIn(chunk.band);
		ChunkPiece::Box whole{
			.south = latitudeOf(chunks().firstRow(chunk.band)),
			.north = latitudeOf(chunks().lastRow(chunk.band)),
			.west = lap * chunk.number,
			.east = lap * (chunk.number + 1),
		};
		const auto countOf = [aboutMeters](double meters) {
			return std::max(1, static_cast<int>(std::lround(meters / aboutMeters)));
		};
		std::vector<ChunkPiece> out;
		const int				strips = countOf((whole.north - whole.south) * radius);
		for (int strip = 0; strip < strips; ++strip) {
			ChunkPiece piece;
			piece.chunkBox = whole;
			piece.box.north = std::lerp(whole.north, whole.south, static_cast<double>(strip) / strips);
			piece.box.south = std::lerp(whole.north, whole.south, static_cast<double>(strip + 1) / strips);
			const double ring = std::cos((piece.box.north + piece.box.south) / 2.0) * radius;
			const int	 across = countOf(lap * ring);
			piece.areaMeters = lap * ring / across * (piece.box.north - piece.box.south) * radius;
			for (int column = 0; column < across; ++column) {
				piece.box.west = std::lerp(whole.west, whole.east, static_cast<double>(column) / across);
				piece.box.east = std::lerp(whole.west, whole.east, static_cast<double>(column + 1) / across);
				out.push_back(piece);
			}
		}
		return out;
	}

	WorldPoint ChunkPiece::at(double across, double down) const {
		return inChunkBy(across, down, glm::dvec2(0.0));
	}

	WorldPoint ChunkPiece::inChunkBy(double across, double down, glm::dvec2 metersAway) const {
		const WorldGrid& grid = WorldGrid::active();
		const double	 radius = static_cast<double>(grid.planet().radiusMillimeters()) * 1e-3;
		const double	 middle = (chunkBox.west + chunkBox.east) / 2.0;
		const double	 halfTurn = (chunkBox.east - chunkBox.west) / 2.0;
		double			 latitude = std::lerp(box.north, box.south, down);
		double			 fromMiddle = std::lerp(box.west, box.east, across) - middle;
		const auto		 toward = [&] {
			  const double ring = std::cos(latitude);
			  const double longitude = middle + fromMiddle;
			  return placeToward(grid.planet(), glm::dvec3{ring * std::cos(longitude), ring * std::sin(longitude), std::sin(latitude)});
		};
		if (metersAway != glm::dvec2(0.0)) {
			const glm::dvec3 to(directionOf(Frame(grid.planet(), toward()).toPlace(metersAway)));
			latitude = std::atan2(to.z, std::hypot(to.x, to.y));
			fromMiddle = std::remainder(std::atan2(to.y, to.x) - middle, 2.0 * std::numbers::pi);
		}
		const double rowMargin = kSideMeters / radius;
		latitude = std::clamp(latitude, chunkBox.south + rowMargin, chunkBox.north - rowMargin);
		const double most = std::max(0.0, halfTurn - rowMargin / std::cos(latitude));
		fromMiddle = std::clamp(fromMiddle, -most, most);
		return toward();
	}

	BoxInChunk WorldGrid::boxInChunk(ChunkCoordinate chunk, const WorldPoint& low, glm::vec2 sizeMeters) const {
		const Frame at(ground, low.place());
		const Frame flat = chunkFrame(chunk);
		BoxInChunk	box{.corner = flat.toMeters(low.place()), .size = sizeMeters};
		box.east = glm::normalize(glm::dvec2(glm::dot(at.east(), flat.east()), glm::dot(at.east(), flat.south())));
		box.south = {-box.east.y, box.east.x};
		box.low = box.high = box.corner;
		for (const glm::dvec2& corner : {box.east * double{sizeMeters.x}, box.south * double{sizeMeters.y}}) {
			box.low += glm::min(corner, glm::dvec2(0.0));
			box.high += glm::max(corner, glm::dvec2(0.0));
		}
		return box;
	}

	std::uint32_t WorldGrid::cellInChunk(const WorldPoint& point, CellSize cellSize) const {
		constexpr std::int64_t kMiddle = 0x8000;
		const glm::dvec2	   at = glm::floor(metersFromMiddle(chunkAt(point), point) / cellSize.meters());
		const auto			   column = static_cast<std::int64_t>(at.x) + kMiddle;
		const auto			   row = static_cast<std::int64_t>(at.y) + kMiddle;
		assert(column >= 0 && column < 2 * kMiddle && row >= 0 && row < 2 * kMiddle && "cells too small to number in a chunk");
		return static_cast<std::uint32_t>(row << 16 | column);
	}

	void WorldGrid::chunksNear(const WorldPoint& point, float radiusMeters, std::vector<ChunkCoordinate>& out) const {
		const std::array<Place, 1> outline{point.place()};
		out = namesOf(globe::chunksNear(borders(), outline, radiusMeters));
	}

	std::vector<ChunkCoordinate> WorldGrid::chunksCovering(const PointRing& ring) const {
		if (ring.empty()) {
			return {};
		}
		std::vector<Place> places;
		places.reserve(ring.size());
		std::ranges::transform(ring, std::back_inserter(places), &WorldPoint::place);
		return namesOf(globe::chunksNear(borders(), places, 0.0));
	}

	std::vector<ChunkCoordinate> WorldGrid::chunksCovering(const WorldPoint& low, glm::dvec2 sizeMeters) const {
		const Frame flat(ground, low.place());
		return chunksCovering(PointRing{
			low,
			flat.toPlace(glm::dvec2(sizeMeters.x, 0.0)),
			flat.toPlace(sizeMeters),
			flat.toPlace(glm::dvec2(0.0, sizeMeters.y)),
		});
	}

	glm::dvec3 WorldGrid::spotMeters(const WorldPoint& point) const {
		return glm::normalize(glm::dvec3(directionOf(point.place()))) * radius;
	}

	WorldCell WorldGrid::cell(const WorldPoint& point, CellSize cellSize) const {
		const glm::dvec3 at = glm::floor(spotMeters(point) / cellSize.meters());
		return WorldCell({static_cast<std::int64_t>(at.x), static_cast<std::int64_t>(at.y), static_cast<std::int64_t>(at.z)});
	}

	WorldPoint WorldGrid::cellCenter(WorldCell cell, CellSize cellSize) const {
		const std::array<std::int64_t, 3> axes = cell.axes();
		const glm::dvec3				  low(static_cast<double>(axes[0]), static_cast<double>(axes[1]), static_cast<double>(axes[2]));
		return placeToward(ground, (low + 0.5) * cellSize.meters());
	}

	float WorldGrid::metersToCell(const WorldPoint& point, WorldCell cell, CellSize cellSize) const {
		const std::array<std::int64_t, 3> axes = cell.axes();
		const glm::dvec3				  low =
			glm::dvec3(static_cast<double>(axes[0]), static_cast<double>(axes[1]), static_cast<double>(axes[2])) * cellSize.meters();
		const glm::dvec3 spot = spotMeters(point);
		return static_cast<float>(glm::length(glm::max(glm::max(low - spot, spot - (low + cellSize.meters())), glm::dvec3(0.0))));
	}

	// Column by column of cells along the axis the ground faces most, those that the flat ground at the point goes through, and
	// as far down as the planet bends away from it.
	template <typename Visit>
	void WorldGrid::eachCellNear(
		const WorldPoint& point, double narrowerMeters, double reachMeters, CellSize cellSize, const Visit& visit
	) const {
		assert(reachMeters <= 2.0 * widestSearchMeters() && "a search too wide for the flat ground at a point");
		using Axes = std::array<std::int64_t, 3>;
		const double	 size = cellSize.meters();
		const glm::dvec3 spot = spotMeters(point);
		const glm::dvec3 up = spot / radius;
		const glm::dvec3 facing = glm::abs(up);
		const int		 thin = facing.x >= facing.y && facing.x >= facing.z ? 0 : (facing.y >= facing.z ? 1 : 2);
		const int		 first = (thin + 1) % 3;
		const int		 second = (thin + 2) % 3;
		const glm::dvec2 slope(-up[first] / up[thin], -up[second] / up[thin]);
		const double	 farthest = reachMeters + 2.0 * size;
		const double	 bend = farthest * farthest / (radius * facing[thin]) + 0.002;

		const auto cellAt = [size](double meters) {
			return static_cast<std::int64_t>(std::floor(meters / size));
		};
		// The lowest cell to come as far up as `meters`, one that only touches it included: its gap is the reach.
		const auto cellUpTo = [size](double meters) {
			return static_cast<std::int64_t>(std::ceil(meters / size)) - 1;
		};
		struct Span {
			double low;
			double high;
		};
		// The cell, from the spot.
		const auto spanOf = [size](std::int64_t cell, double from) {
			const double low = static_cast<double>(cell) * size - from;
			return Span{.low = low, .high = low + size};
		};
		const auto gapTo = [](const Span& span) {
			return std::max({span.low, 0.0, -span.high});
		};
		const auto riseOver = [](const Span& span, double rise) {
			return Span{.low = std::min(span.low * rise, span.high * rise), .high = std::max(span.low * rise, span.high * rise)};
		};
		const double reachSquared = reachMeters * reachMeters;
		const double narrowerSquared = narrowerMeters < 0.0 ? -1.0 : narrowerMeters * narrowerMeters;
		Axes		 axes{};
		for (std::int64_t a = cellUpTo(spot[first] - reachMeters); a <= cellAt(spot[first] + reachMeters); ++a) {
			const Span	 spanA = spanOf(a, spot[first]);
			const Span	 riseA = riseOver(spanA, slope.x);
			const double gapA = gapTo(spanA);
			for (std::int64_t b = cellUpTo(spot[second] - reachMeters); b <= cellAt(spot[second] + reachMeters); ++b) {
				const Span	 spanB = spanOf(b, spot[second]);
				const Span	 riseB = riseOver(spanB, slope.y);
				const double gapB = gapTo(spanB);
				const double aside = gapA * gapA + gapB * gapB;
				if (aside > reachSquared) {
					continue;
				}
				const std::int64_t last = cellAt(spot[thin] + riseA.high + riseB.high + bend);
				for (std::int64_t c = cellAt(spot[thin] + riseA.low + riseB.low - bend); c <= last; ++c) {
					const double gapC = gapTo(spanOf(c, spot[thin]));
					const double squared = aside + gapC * gapC;
					if (squared <= reachSquared && squared > narrowerSquared) {
						axes[static_cast<std::size_t>(first)] = a;
						axes[static_cast<std::size_t>(second)] = b;
						axes[static_cast<std::size_t>(thin)] = c;
						visit(WorldCell(axes));
					}
				}
			}
		}
	}

	void WorldGrid::cellsNear(const WorldPoint& point, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out) const {
		cellsBetween(point, -1.0F, radiusMeters, cellSize, out);
	}

	void WorldGrid::cellsBetween(
		const WorldPoint& point, float narrowerMeters, float radiusMeters, CellSize cellSize, std::vector<WorldCell>& out
	) const {
		out.clear();
		eachCellNear(point, narrowerMeters, radiusMeters, cellSize, [&out](const WorldCell& cell) { out.push_back(cell); });
	}

	std::vector<WorldCell> WorldGrid::cellsCovering(const WorldPoint& low, glm::dvec2 sizeMeters, CellSize cellSize) const {
		const Frame			   middle(ground, Frame(ground, low.place()).toPlace(sizeMeters * 0.5));
		const glm::dvec2	   most = sizeMeters * 0.5 + metersFromCellCenter(cellSize) * 2.0;
		std::vector<WorldCell> out;
		eachCellNear(middle.origin(), -1.0, glm::length(sizeMeters) * 0.5 + 0.01, cellSize, [&](const WorldCell& cell) {
			const glm::dvec2 at = glm::abs(middle.toMeters(cellCenter(cell, cellSize).place()));
			if (at.x <= most.x && at.y <= most.y) {
				out.push_back(cell);
			}
		});
		return out;
	}

} // namespace world
