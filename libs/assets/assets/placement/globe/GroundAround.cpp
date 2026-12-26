#include "GroundAround.h"

#include <core/IntegerDivision.h>
#include <math/DeterministicMath.h>
#include <world/globe/GroundAmounts.h>
#include <world/globe/GroundSpecks.h>
#include <world/globe/MeshSlope.h>
#include <world/globe/WaterDepth.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace assets::globe {

	using geometry::globe::Frame;
	using geometry::globe::GroundPatch;
	using geometry::globe::Place;
	using world::globe::MeshPoint;
	using world::globe::MeshTriangle;
	using world::globe::MeshWindow;

	namespace {

		constexpr std::size_t  kBorderStep = 8;	   // mesh points
		constexpr double	   kCellMeters = 16.0; // of ground, that patches are found by
		constexpr std::int64_t kSquarePoints = 32; // on a side
		// A shore has a say 8 m off, by the slopes there. That takes 11 with the mesh point beside the square, and dropSpecks less.
		constexpr auto kSquareMargin = static_cast<std::int64_t>(kWaterByLandMeters);

		// No mud is further than this from the water that it lies by.
		constexpr double kMudMeters = 8.0;

		// Between two of the spots looked at for a ground near by.
		constexpr double kLookMeters = 0.75;
		constexpr int	 kLookWays = 8;

		// Row `row` of the mesh, from the point `sector` sectors of so many round the planet, to the next, and the margin.
		MeshWindow::Run runOf(std::int64_t points, std::int64_t sector, std::int64_t sectors) {
			if (sectors == 1) {
				return {.first = 0, .count = points, .points = points};
			}
			const std::int64_t first = geometry::floorDiv(sector * points, sectors) - kSquareMargin - 1;
			const std::int64_t last = geometry::floorDiv((sector + 1) * points, sectors) + kSquareMargin + 1;
			if (last - first + 1 >= points) {
				return {.first = 0, .count = points, .points = points};
			}
			return {.first = first, .count = last - first + 1, .points = points};
		}

	} // namespace

	class GroundAround::Patch {
	  public:
		Patch(const geometry::globe::Planet& planet, const GroundPatch& patch)
			: frame(planet, patch.loops.front().front()) {
			for (const std::vector<Place>& loop : patch.loops) {
				for (std::size_t i = 0; i < loop.size(); ++i) {
					sides.emplace_back(frame.toMeters(loop[i]), frame.toMeters(loop[(i + 1) % loop.size()]));
					low = glm::min(low, sides.back().first);
					high = glm::max(high, sides.back().first);
				}
			}
		}

		bool has(const Place& place) const {
			const glm::dvec2 at = frame.toMeters(place);
			if (!(at.x >= low.x && at.x <= high.x && at.y >= low.y && at.y <= high.y)) {
				return false;
			}
			bool isInside = false;
			for (const auto& [from, to] : sides) {
				if ((from.y > at.y) != (to.y > at.y) && at.x < from.x + (to.x - from.x) * (at.y - from.y) / (to.y - from.y)) {
					isInside = !isInside;
				}
			}
			return isInside;
		}

	  private:
		Frame										   frame;
		std::vector<std::pair<glm::dvec2, glm::dvec2>> sides;
		glm::dvec2									   low{std::numeric_limits<double>::max()};
		glm::dvec2									   high{std::numeric_limits<double>::lowest()};
	};

	struct GroundAround::Square {
		MeshWindow				   points;
		world::globe::BiomeRegions biomes;
		// The land painted there, once asked for.
		std::unique_ptr<const world::globe::ChunkGround>   ground;
		std::unique_ptr<const world::globe::GroundAnswers> answers;

		world::Biome biomeOf(const MeshPoint& point) const {
			return biomes.biomes.size() == 1 ? biomes.biomes.front() : biomes.biomes[points.number(point)];
		}
	};

	GroundAround::~GroundAround() = default;

	GroundAround::GroundAround(const Args& given)
		: args(given),
		  flat(given.chunks.frame(given.ground.name)) {
		if (args.ground.biomes.isOne()) {
			all = args.ground.biomes.first();
		}
		glm::dvec2					 low(std::numeric_limits<double>::max());
		glm::dvec2					 high(std::numeric_limits<double>::lowest());
		const std::vector<MeshPoint> points = args.chunks.border(args.ground.name);
		for (std::size_t i = 0; i < points.size(); i += kBorderStep) {
			border.push_back(flat.toMeters(args.chunks.mesh().place(points[i])));
			low = glm::min(low, border.back());
			high = glm::max(high, border.back());
		}
		low -= args.meters + kBorderSlackMeters;
		high += args.meters + kBorderSlackMeters;
		corner = low;
		columns = static_cast<std::int64_t>((high.x - low.x) / kCellMeters) + 1;
		rows = static_cast<std::int64_t>((high.y - low.y) / kCellMeters) + 1;

		for (const std::span<const GroundPatch>& some : {args.water, args.wadedWater}) {
			for (const GroundPatch& patch : some) {
				// Its box, in the chunk's frame. A line there is as straight as in its own, so its corners bound it.
				glm::dvec2 patchLow(std::numeric_limits<double>::max());
				glm::dvec2 patchHigh(std::numeric_limits<double>::lowest());
				for (const std::vector<Place>& loop : patch.loops) {
					for (const Place& place : loop) {
						const glm::dvec2 at = flat.toMeters(place);
						patchLow = glm::min(patchLow, at);
						patchHigh = glm::max(patchHigh, at);
					}
				}
				patchLow = glm::max(patchLow - 0.01, low);
				patchHigh = glm::min(patchHigh + 0.01, high);
				if (!(patchLow.x < patchHigh.x && patchLow.y < patchHigh.y)) {
					continue;
				}
				cells.resize(static_cast<std::size_t>(columns * rows));
				eachCell(patchLow, patchHigh, [&](std::size_t cell) { cells[cell].push_back(static_cast<std::uint32_t>(patches.size())); });
				patches.emplace_back(args.chunks.mesh().planet(), patch);
				water.push_back(&patch);
			}
		}
	}

	template <typename Visit>
	void GroundAround::eachCell(const glm::dvec2& low, const glm::dvec2& high, const Visit& visit) const {
		const glm::dvec2   from = glm::floor((low - corner) / kCellMeters);
		const glm::dvec2   to = glm::floor((high - corner) / kCellMeters);
		const std::int64_t lastRow = std::min(static_cast<std::int64_t>(to.y), rows - 1);
		const std::int64_t lastColumn = std::min(static_cast<std::int64_t>(to.x), columns - 1);
		for (std::int64_t row = std::max(static_cast<std::int64_t>(from.y), std::int64_t{0}); row <= lastRow; ++row) {
			for (std::int64_t column = std::max(static_cast<std::int64_t>(from.x), std::int64_t{0}); column <= lastColumn; ++column) {
				visit(static_cast<std::size_t>(row * columns + column));
			}
		}
	}

	void GroundAround::markWater() {
		const auto				  count = static_cast<std::size_t>(columns * rows);
		std::vector<std::uint8_t> hasWater(count, 0);
		for (std::size_t cell = 0; cell < cells.size(); ++cell) {
			hasWater[cell] = cells[cell].empty() ? 0 : 1;
		}
		if (!all || world::isBiomeWater(*all)) {
			const world::globe::GroundMesh& mesh = args.chunks.mesh();
			const MeshWindow				known = args.chunks.window(args.ground.name, world::globe::kBiomesBeyondMeters);
			for (std::int64_t row = known.firstRow(); row <= known.lastRow(); ++row) {
				known.eachIn(row, [&](std::int64_t index, double, std::size_t) {
					const MeshPoint point{.row = row, .index = index};
					if (args.ground.biomes.has(point) && world::isBiomeWater(args.ground.biomes.at(point))) {
						const glm::dvec2 at = flat.toMeters(mesh.place(point));
						eachCell(at, at, [&](std::size_t cell) { hasWater[cell] = 1; });
					}
				});
			}
		}
		isByWater.assign(count, 0);
		for (std::size_t cell = 0; cell < count; ++cell) {
			if (hasWater[cell] != 0) {
				const auto		 number = static_cast<std::int64_t>(cell);
				const glm::dvec2 low =
					corner + kCellMeters * glm::dvec2(static_cast<double>(number % columns), static_cast<double>(number / columns));
				eachCell(low - kMudMeters, low + kCellMeters + kMudMeters, [&](std::size_t near) { isByWater[near] = 1; });
			}
		}
	}

	bool GroundAround::mayHaveMud(const Place& place, double meters) {
		const glm::dvec2 at = flat.toMeters(place);
		if (isByWater.empty()) {
			markWater();
		}
		bool isMarked = false;
		eachCell(at - meters, at + meters, [&](std::size_t cell) { isMarked = isMarked || isByWater[cell] != 0; });
		const double toBorder = metersToBorder(at);
		const bool	 isOwn = args.chunks.chunkAt(place) == args.ground.name;
		if (isMarked) {
			// Well inside, the chunk has all the shores that matter.
			return !isOwn || toBorder < meters + kMudMeters + kBorderSlackMeters ||
				   std::isfinite(args.answers.metersToWater(place, meters + kMudMeters));
		}
		// The biomes past the border are known so far.
		constexpr double kKnownMeters = static_cast<double>(world::globe::kBiomesBeyondMeters) - 1.0;
		const double	 outside = isOwn ? -std::max(toBorder - kBorderSlackMeters, 0.0) : toBorder;
		return outside + meters + kMudMeters > kKnownMeters;
	}

	double GroundAround::metersToBorder(const glm::dvec2& at) const {
		double best = std::numeric_limits<double>::max();
		for (const glm::dvec2& point : border) {
			const glm::dvec2 gap = at - point;
			best = std::min(best, glm::dot(gap, gap));
		}
		return std::sqrt(best);
	}

	GroundAround::Square& GroundAround::squareWith(const MeshPoint& point) {
		const world::globe::RowLattice& rowsOfMesh = args.chunks.mesh().rows();
		const std::int64_t				block = geometry::floorDiv(point.row, kSquarePoints);
		const std::int64_t				firstRow = std::max(block * kSquarePoints - kSquareMargin, rowsOfMesh.southPole());
		const std::int64_t				lastRow = std::min((block + 1) * kSquarePoints - 1 + kSquareMargin, rowsOfMesh.northPole());
		const std::int64_t				fewest = std::min(rowsOfMesh.pointsIn(firstRow), rowsOfMesh.pointsIn(lastRow));
		// By a pole the whole of its cap: what is near there is on every side.
		const std::int64_t sectors = fewest < 8 * kSquarePoints ? 1 : fewest / kSquarePoints;
		const std::int64_t points = rowsOfMesh.pointsIn(point.row);
		const std::int64_t index = ((point.index % points) + points) % points;
		const std::int64_t sector = index * sectors / points;

		std::unique_ptr<Square>& square = squares[{block, sector}];
		if (!square) {
			std::vector<MeshWindow::Run> runs;
			for (std::int64_t row = firstRow; row <= lastRow; ++row) {
				runs.push_back(runOf(rowsOfMesh.pointsIn(row), sector, sectors));
			}
			square = std::make_unique<Square>(
				Square{.points = MeshWindow(firstRow, std::move(runs)), .biomes = {}, .ground = {}, .answers = {}}
			);
			square->biomes = world::globe::biomeRegions({.mesh = args.chunks.mesh(), .window = square->points, .planet = args.planet});
		}
		return *square;
	}

	world::Biome GroundAround::biomeOf(const MeshPoint& point) {
		return args.ground.biomes.has(point) ? args.ground.biomes.at(point) : squareWith(point).biomeOf(point);
	}

	world::Biome GroundAround::biomeAt(const Place& place) {
		const MeshTriangle triangle = meshTriangleAt(args.chunks.mesh(), glm::dvec3(directionOf(place)));
		return biomeOf(triangle.points[static_cast<std::size_t>(std::ranges::max_element(triangle.weights) - triangle.weights.begin())]);
	}

	bool GroundAround::isInSea(const MeshTriangle& triangle) {
		int wetPoints = 0;
		for (const MeshPoint& point : triangle.points) {
			wetPoints += world::isBiomeWater(biomeOf(point)) ? 1 : 0;
		}
		if (wetPoints == 0 || wetPoints == 3) {
			return wetPoints == 3;
		}
		// A shore goes through, straight from side to side.
		const Square& square = squareWith(triangle.points[0]);
		double		  into = 0.0;
		for (std::size_t i = 0; i < triangle.points.size(); ++i) {
			into += triangle.weights[i] * static_cast<double>(square.biomes.sea[square.points.number(triangle.points[i])]);
		}
		return into >= 0.0;
	}

	bool GroundAround::isWet(const Place& place) {
		if (!patches.empty()) {
			const glm::dvec2 at = flat.toMeters(place);
			bool			 isInside = false;
			eachCell(at, at, [&](std::size_t cell) {
				isInside = std::ranges::any_of(cells[cell], [&](std::uint32_t patch) { return patches[patch].has(place); });
			});
			if (isInside) {
				return true;
			}
		}
		const MeshTriangle triangle = meshTriangleAt(args.chunks.mesh(), glm::dvec3(directionOf(place)));
		return isInSea(triangle);
	}

	std::optional<world::Surface> GroundAround::landAt(const Place& place) {
		const world::globe::GroundMesh& mesh = args.chunks.mesh();
		const MeshTriangle				triangle = meshTriangleAt(mesh, glm::dvec3(directionOf(place)));
		if (std::ranges::all_of(triangle.points, [&](const MeshPoint& point) { return args.ground.points.has(point); })) {
			return args.answers.surfaceAt(place);
		}
		Square& square = squareWith(triangle.points[0]);
		if (!square.answers) {
			std::vector<GroundPatch> near;
			near.reserve(water.size());
			for (const GroundPatch* patch : water) {
				near.push_back(*patch);
			}
			std::vector<float> depth = waterDepth(mesh, square.points, near);
			std::vector<float> sea = square.biomes.sea;
			if (square.biomes.allWater) {
				sea.assign(square.points.size(), world::globe::kFarthestFromEdge);
			}
			if (depth.empty()) {
				depth = std::move(sea);
			} else if (!sea.empty()) {
				std::ranges::transform(depth, sea, depth.begin(), [](float one, float other) { return std::max(one, other); });
			}
			world::globe::GroundCover cover = world::globe::groundCover(
				{.mesh = mesh,
				 .window = square.points,
				 .biomes = square.biomes,
				 .depth = depth,
				 .worldSeed = args.planet.world().params.seed}
			);
			dropSpecks(cover, mesh, square.points);
			square.ground = std::make_unique<const world::globe::ChunkGround>(world::globe::ChunkGround{
				.name = args.ground.name,
				.points = square.points,
				.amounts = std::move(cover.amounts),
				.biomes = args.ground.biomes,
				.edges = {},
				.water = {},
				.deepWater = {},
				.wadedWater = {},
			});
			square.answers = std::make_unique<const world::globe::GroundAnswers>(args.chunks, *square.ground, args.field);
		}
		return square.answers->surfaceAt(place);
	}

	bool GroundAround::isNear(const Place& place, world::Surface surface, double meters) {
		if (surface == world::Surface::Mud && !mayHaveMud(place, meters)) {
			return false;
		}
		const auto isThere = [&](const Place& spot) {
			if (surface == world::Surface::Water) {
				return isWet(spot);
			}
			return landAt(spot) == surface && !isWet(spot); // the bed under water has a ground too
		};
		if (isThere(place)) {
			return true;
		}
		const Frame around(args.chunks.mesh().planet(), place);
		const int	rings = static_cast<int>(std::ceil(meters / kLookMeters));
		for (int ring = 1; ring <= rings; ++ring) {
			const double reach = meters * ring / rings;
			const int	 ways = kLookWays * ring;
			for (int way = 0; way < ways; ++way) {
				const double angle = 2.0 * std::numbers::pi * way / ways;
				if (isThere(around.toPlace(reach * glm::dvec2(foundation::det_math::cos(angle), foundation::det_math::sin(angle))))) {
					return true;
				}
			}
		}
		return false;
	}

} // namespace assets::globe
