#include "PlantCells.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cmath>
#include <numbers>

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

	} // namespace

	PlantCells::PlantCells(const Args& args)
		: chunks(args.chunks),
		  cells(args.chunks.mesh().planet(), args.spacingMeters),
		  seed(args.seed) {}

	std::vector<PlantCells::Spot> PlantCells::in(ChunkName name) const {
		namespace det_math = foundation::det_math;
		constexpr double kSideSlack = 2.0; // points of the mesh: a chunk's side goes from point to point along its meridian

		const RowLattice& rows = chunks.mesh().rows();
		const double	  radius = rows.radiusMeters();
		const double	  south = rows.northMeters(chunks.firstRow(name.band));
		const double	  north = rows.northMeters(chunks.lastRow(name.band));
		const Meridian	  west = chunks.westSide(name);
		const Meridian	  east = chunks.eastSide(name);
		const auto		  turnOf = [](const Meridian& side) {
			   return static_cast<double>(side.part) / static_cast<double>(side.whole);
		};

		std::vector<Spot> out;
		// One row more each way, as rounding can take a spot over the border of a band.
		const std::int64_t firstRow = std::max(cells.rowsRound(south).row - 1, cells.southPole());
		const std::int64_t lastRow = std::min(cells.rowsRound(north).row + 1, cells.northPole() - 1);
		for (std::int64_t row = firstRow; row <= lastRow; ++row) {
			const double	   from = cells.northMeters(row);
			const double	   to = cells.northMeters(row + 1);
			const std::int64_t count = std::max<std::int64_t>((cells.pointsIn(row) + cells.pointsIn(row + 1)) / 2, 1);
			const auto		   perTurn = static_cast<double>(count);
			// The mesh has the fewest points, and so the widest steps, in whichever of its rows here is nearest a pole.
			const auto fewest = static_cast<double>(std::min(
				rows.pointsIn(rows.rowsRound(std::clamp(from, south, north)).row),
				rows.pointsIn(rows.rowsRound(std::clamp(to, south, north)).row + 1)
			));
			const auto first = static_cast<std::int64_t>(std::floor((turnOf(west) - kSideSlack / fewest) * perTurn));
			const auto last = static_cast<std::int64_t>(std::floor((turnOf(east) + kSideSlack / fewest) * perTurn));
			for (std::int64_t i = first; i <= std::min(last, first + count - 1); ++i) {
				const std::int64_t	cell = ((i % count) + count) % count;
				const std::uint64_t roll =
					mixed(mixed(seed ^ static_cast<std::uint64_t>(row) * 0x9E3779B97F4A7C15U) + static_cast<std::uint64_t>(cell));
				// Not std::lerp, whose rounding is left to each standard library (D14).
				const double	 latitude = (from + (to - from) * unitOf(mixed(roll ^ 1U))) / radius;
				const double	 longitude = 2.0 * std::numbers::pi * ((static_cast<double>(cell) + unitOf(mixed(roll ^ 2U))) / perTurn);
				const double	 ring = det_math::cos(latitude);
				const glm::dvec3 way{ring * det_math::cos(longitude), ring * det_math::sin(longitude), det_math::sin(latitude)};
				const Place		 place = placeToward(chunks.mesh().planet(), way);
				if (chunks.chunkAt(place) == name) {
					out.push_back({.place = place, .roll = roll});
				}
			}
		}
		return out;
	}

} // namespace world::globe
