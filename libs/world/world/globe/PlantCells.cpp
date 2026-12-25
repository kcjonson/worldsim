#include "PlantCells.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>
#include <utility>

namespace world::globe {

	using geometry::globe::Place;

	namespace {

		std::uint64_t mixed(std::uint64_t value) {
			value = (value ^ value >> 30U) * 0xBF58476D1CE4E5B9U;
			value = (value ^ value >> 27U) * 0x94D049BB133111EBU;
			return value ^ value >> 31U;
		}

		double unitOf(std::uint64_t roll) {
			return static_cast<double>(roll >> 11U) * (1.0 / 9007199254740992.0);
		}

		std::uint64_t mixedRow(std::uint64_t seed, std::int64_t row) {
			return mixed(seed ^ static_cast<std::uint64_t>(row) * 0x9E3779B97F4A7C15U);
		}

		// Cells: more than a spot of a chunk can lie outside its meridians.
		constexpr std::int64_t kMostAside = 4;

		// Points of the mesh: a chunk's side goes from point to point along its meridian.
		constexpr double kSideSlack = 2.0;

		double turnOf(const Meridian& side) {
			return static_cast<double>(side.part) / static_cast<double>(side.whole);
		}

		// The share of a lap to each side of a place, `ring` metres from the planet's axis, that ground within `meters` of it can lie.
		double turnWithin(double meters, double ring) {
			return ring <= meters + 1.0
					   ? 1.0
					   : foundation::det_math::atan2(meters, std::sqrt(ring * ring - meters * meters)) / (2.0 * std::numbers::pi);
		}

	} // namespace

	PlantCells::PlantCells(const Args& args)
		: chunks(args.chunks),
		  cells(args.chunks.mesh().planet(), args.spacingMeters),
		  seed(args.seed),
		  mostChance(args.mostChance) {
		assert(args.spacingMeters >= 1.0 && "a side's slack would be more than kMostAside cells");
	}

	std::int64_t PlantCells::cellsIn(std::int64_t row) const {
		return std::max<std::int64_t>((cells.pointsIn(row) + cells.pointsIn(row + 1)) / 2, 1);
	}

	template <typename Visit>
	void PlantCells::each(ChunkName name, double meters, bool isInsideToo, const Visit& visit) const {
		const RowLattice& rows = chunks.mesh().rows();
		const double	  south = rows.northMeters(chunks.firstRow(name.band));
		const double	  north = rows.northMeters(chunks.lastRow(name.band));
		const double	  west = turnOf(chunks.westSide(name));
		const double	  east = turnOf(chunks.eastSide(name));

		// One row more each way, as rounding can take a spot over the border of a band.
		const std::int64_t firstRow = std::max(cells.rowsRound(std::max(south - meters, -rows.poleMeters())).row - 1, cells.southPole());
		const std::int64_t lastRow = std::min(cells.rowsRound(std::min(north + meters, rows.poleMeters())).row + 1, cells.northPole() - 1);
		for (std::int64_t row = firstRow; row <= lastRow; ++row) {
			const double	   from = cells.northMeters(row);
			const double	   to = cells.northMeters(row + 1);
			const std::int64_t count = cellsIn(row);
			const auto		   perTurn = static_cast<double>(count);
			// The mesh has the fewest points, and so the widest steps, in whichever of its rows here is nearest a pole.
			const auto	 fewest = static_cast<double>(std::min(
				  rows.pointsIn(rows.rowsRound(std::clamp(from, south, north)).row),
				  rows.pointsIn(rows.rowsRound(std::clamp(to, south, north)).row + 1)
			  ));
			const double slack = kSideSlack / fewest;
			const double ring =
				rows.radiusMeters() * foundation::det_math::cos(std::max(std::abs(from), std::abs(to)) / rows.radiusMeters());
			const double reach = slack + (meters > 0.0 ? turnWithin(meters, ring) : 0.0);
			const auto	 first = static_cast<std::int64_t>(std::floor((west - reach) * perTurn));
			const auto	 last = std::min(static_cast<std::int64_t>(std::floor((east + reach) * perTurn)), first + count - 1);

			// A row of the mesh bends 0.3 m off the line between its points at most.
			const bool isRowInside = from > south + 1.0 && to < north - 1.0;
			const auto insideFrom = isRowInside ? static_cast<std::int64_t>(std::ceil((west + slack) * perTurn)) : last + 1;
			const auto insideTo = isRowInside ? static_cast<std::int64_t>(std::floor((east - slack) * perTurn)) : last + 1;

			const std::uint64_t rowRoll = mixedRow(seed, row);
			for (std::int64_t i = first; i <= last; ++i) {
				const bool isInside = i >= insideFrom && i < insideTo;
				if (isInside && !isInsideToo) {
					i = insideTo - 1;
					continue;
				}
				Cell cell{.row = row, .number = ((i % count) + count) % count, .inRow = count};
				cell.roll = mixed(rowRoll + static_cast<std::uint64_t>(cell.number));
				cell.chance = unitOf(mixed(cell.roll ^ 3U));
				if (cell.chance < mostChance) {
					visit(cell, isInside);
				}
			}
		}
	}

	Place PlantCells::placeIn(const Cell& cell) const {
		namespace det_math = foundation::det_math;
		const double from = cells.northMeters(cell.row);
		const double to = cells.northMeters(cell.row + 1);
		// Not std::lerp, whose rounding is left to each standard library, and every machine has to grow the same plants.
		const double latitude = (from + (to - from) * unitOf(mixed(cell.roll ^ 1U))) / cells.radiusMeters();
		const double longitude =
			2.0 * std::numbers::pi * ((static_cast<double>(cell.number) + unitOf(mixed(cell.roll ^ 2U))) / static_cast<double>(cell.inRow));
		const double	 ring = det_math::cos(latitude);
		const glm::dvec3 way{ring * det_math::cos(longitude), ring * det_math::sin(longitude), det_math::sin(latitude)};
		return placeToward(chunks.mesh().planet(), way);
	}

	std::int64_t PlantCells::firstCell(ChunkName name, std::int64_t row) const {
		return static_cast<std::int64_t>(std::floor(turnOf(chunks.westSide(name)) * static_cast<double>(cellsIn(row)))) - kMostAside;
	}

	PlantCells::Box PlantCells::boxOf(ChunkName name) const {
		const RowLattice& rows = chunks.mesh().rows();
		Box				  box{
						  .firstRow = std::max(cells.rowsRound(rows.northMeters(chunks.firstRow(name.band))).row - 1, cells.southPole()),
						  .lastRow = std::min(cells.rowsRound(rows.northMeters(chunks.lastRow(name.band))).row + 1, cells.northPole() - 1),
		  };
		// Rows get longer toward the equator all the way, so one end or the other, or the equator, has the longest.
		const std::int64_t longest = box.firstRow > 0 ? box.firstRow : std::min<std::int64_t>(box.lastRow, 0);
		box.widest = cellsIn(longest) / chunks.chunksIn(name.band) + 2 * kMostAside + 2;
		return box;
	}

	std::uint32_t PlantCells::numberOf(ChunkName name, const Box& box, const Cell& cell) const {
		const std::int64_t across = ((cell.number - firstCell(name, cell.row)) % cell.inRow + cell.inRow) % cell.inRow;
		assert(cell.row >= box.firstRow && cell.row <= box.lastRow && across < box.widest);
		return static_cast<std::uint32_t>((cell.row - box.firstRow) * box.widest + across);
	}

	std::vector<PlantCells::Spot> PlantCells::in(ChunkName name) const {
		std::vector<Spot> out;
		const Box		  box = boxOf(name);
		each(name, 0.0, true, [&](const Cell& cell, bool isInside) {
			const Place place = placeIn(cell);
			if (isInside || chunks.chunkAt(place) == name) {
				out.push_back({.place = place, .roll = cell.roll, .chance = cell.chance, .number = numberOf(name, box, cell)});
			}
		});
		return out;
	}

	std::vector<PlantCells::SpotBeyond> PlantCells::beyond(ChunkName name, double meters) const {
		std::vector<SpotBeyond>				   out;
		std::vector<std::pair<ChunkName, Box>> boxes; // a handful
		each(name, meters, false, [&](const Cell& cell, bool) {
			const Place		place = placeIn(cell);
			const ChunkName chunk = chunks.chunkAt(place);
			if (chunk == name) {
				return;
			}
			auto known = std::ranges::find(boxes, chunk, &std::pair<ChunkName, Box>::first);
			if (known == boxes.end()) {
				known = boxes.insert(boxes.end(), {chunk, boxOf(chunk)});
			}
			out.push_back(
				{.chunk = chunk,
				 .spot = {.place = place, .roll = cell.roll, .chance = cell.chance, .number = numberOf(chunk, known->second, cell)}}
			);
		});
		return out;
	}

} // namespace world::globe
