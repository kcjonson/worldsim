#include "GroundNoise.h"

#include <math/DeterministicMath.h>
#include <random/HashNoise.h>

#include <algorithm>
#include <numbers>

namespace world::globe {

	GroundNoise::GroundNoise(const Args& args)
		: lattice(args.planet, args.wavelengthMeters, foundation::detail::hashToFloat(foundation::hash3(0, -2, 0, args.seed))),
		  spacing(args.wavelengthMeters),
		  seed(args.seed) {}

	GroundNoise::Reader GroundNoise::reader(double northMeters) const {
		const RowLattice::Between between = lattice.rowsRound(northMeters);
		Reader					  out;
		out.seed = seed;
		out.blend = foundation::detail::quintic(static_cast<float>(between.share));
		for (std::int64_t side = 0; side < 2; ++side) {
			Reader::Row& row = out.rows[static_cast<std::size_t>(side)];
			row.row = between.row + side;
			row.cells = lattice.pointsIn(row.row);
			row.start = foundation::detail::hashToFloat(foundation::hash3(static_cast<std::int32_t>(row.row), -1, 0, seed));
			row.north = static_cast<float>((northMeters - lattice.northMeters(row.row)) / spacing);
		}
		return out;
	}

	void GroundNoise::Reader::readCorner(const Row& row, std::int64_t cell, float (&corner)[2]) const {
		const std::int64_t wrapped = cell >= row.cells ? cell - row.cells : cell;
		float			   unused = 0.0F;
		foundation::detail::gradient(
			foundation::hash3(static_cast<std::int32_t>(wrapped), static_cast<std::int32_t>(row.row), 0, seed), corner[0], corner[1], unused
		);
	}

	void GroundNoise::Reader::moveTo(Row& row, std::int64_t cell) const {
		if (cell == row.cell) {
			return;
		}
		if (cell == row.cell + 1 && row.cell >= 0) {
			row.west[0] = row.east[0];
			row.west[1] = row.east[1];
		} else {
			readCorner(row, cell, row.west);
		}
		readCorner(row, cell + 1, row.east);
		row.cell = cell;
	}

	float GroundNoise::Reader::along(Row& row, double turn) const {
		if (row.cells == 1) {
			// A pole is one corner, with one slope over flat ground.
			if (row.cell != 0) {
				readCorner(row, 0, row.west);
				row.cell = 0;
			}
			const double longitude = 2.0 * std::numbers::pi * turn;
			const float	 out = row.north < 0.0F ? -row.north : row.north;
			return out * (row.west[0] * static_cast<float>(foundation::det_math::cos(longitude)) +
						  row.west[1] * static_cast<float>(foundation::det_math::sin(longitude)));
		}
		const double	   at = turn * static_cast<double>(row.cells) + row.start;
		const std::int64_t cell = static_cast<std::int64_t>(at);
		moveTo(row, cell);
		const float east = static_cast<float>(at - static_cast<double>(cell));
		return foundation::detail::lerp(
			row.west[0] * east + row.west[1] * row.north,
			row.east[0] * (east - 1.0F) + row.east[1] * row.north,
			foundation::detail::quintic(east)
		);
	}

	void GroundNoise::Reader::along(Row& row, std::span<const double> turns, float* out) const {
		if (row.cells == 1) {
			for (std::size_t i = 0; i < turns.size(); ++i) {
				out[i] = along(row, turns[i]);
			}
			return;
		}
		const auto cells = static_cast<double>(row.cells);
		for (std::size_t from = 0; from < turns.size();) {
			// `out` holds how far east of its cell's west corner each place is, until the cell's last place is known.
			const auto	cell = static_cast<std::int64_t>(turns[from] * cells + row.start);
			const auto	west = static_cast<double>(cell);
			std::size_t to = from;
			for (; to < turns.size(); ++to) {
				const double east = turns[to] * cells + row.start - west;
				if (!(east >= 0.0 && east < 1.0)) {
					break;
				}
				out[to] = static_cast<float>(east);
			}
			moveTo(row, cell);
			const float westSlope = row.west[0];
			const float eastSlope = row.east[0];
			const float westRise = row.west[1] * row.north;
			const float eastRise = row.east[1] * row.north;
			for (std::size_t i = from; i < to; ++i) {
				const float east = out[i];
				out[i] = foundation::detail::lerp(
					westSlope * east + westRise, eastSlope * (east - 1.0F) + eastRise, foundation::detail::quintic(east)
				);
			}
			from = to;
		}
	}

	float GroundNoise::Reader::at(double turn) {
		// The row beside a pole can be over a wavelength from it, and a slope that long goes past 1.
		return std::clamp(foundation::detail::lerp(along(rows[0], turn), along(rows[1], turn), blend), -1.0F, 1.0F);
	}

	void GroundNoise::Reader::read(std::span<const double> turns, std::span<float> out) {
		constexpr std::size_t	   kAtOnce = 64;
		std::array<float, kAtOnce> south;
		std::array<float, kAtOnce> north;
		for (std::size_t from = 0; from < turns.size(); from += kAtOnce) {
			const std::span<const double> some = turns.subspan(from, std::min(kAtOnce, turns.size() - from));
			along(rows[0], some, south.data());
			along(rows[1], some, north.data());
			for (std::size_t i = 0; i < some.size(); ++i) {
				out[from + i] = std::clamp(foundation::detail::lerp(south[i], north[i], blend), -1.0F, 1.0F);
			}
		}
	}

} // namespace world::globe
