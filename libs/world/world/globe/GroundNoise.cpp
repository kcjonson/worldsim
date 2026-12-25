#include "GroundNoise.h"

#include <math/DeterministicMath.h>
#include <random/HashNoise.h>

#include <cassert>
#include <cmath>
#include <numbers>

namespace world::globe {

	namespace {

		constexpr double kCellsPerWave = 2.0;
		constexpr float	 kReachCells = 2.0F;
		constexpr float	 kPerReachSquared = 1.0F / (kReachCells * kReachCells);

		// A row of fewer points than this is laid out round its pole.
		constexpr std::int64_t kPoleCells = 40;

		// The slopes run every way there is, each as steep as the next: the wave strays from 0 by a quarter as a rule.
		constexpr std::uint32_t kWays = 64;
		constexpr float			kSteepness = 0.378F;

		struct Way {
			float east = 0.0F;
			float north = 0.0F;
		};

		Way wayAt(std::int64_t cell, std::int64_t row, std::uint32_t seed) {
			static const std::array<Way, kWays> ways = [] {
				std::array<Way, kWays> out;
				for (std::uint32_t i = 0; i < kWays; ++i) {
					const double angle = 2.0 * std::numbers::pi * i / kWays;
					out[i] = {
						kSteepness * static_cast<float>(foundation::det_math::cos(angle)),
						kSteepness * static_cast<float>(foundation::det_math::sin(angle))
					};
				}
				return out;
			}();
			return ways[foundation::hash3(static_cast<std::int32_t>(cell), static_cast<std::int32_t>(row), 0, seed) % kWays];
		}

		// How much is left of a slope, by the square of how far away its point is, in cells.
		float leftAt(float squared) {
			const float left = std::max(0.0F, 1.0F - squared * kPerReachSquared);
			return left * left * left;
		}

	} // namespace

	GroundNoise::GroundNoise(const Args& args)
		: lattice(
			  args.planet,
			  args.wavelengthMeters / kCellsPerWave,
			  foundation::detail::hashToFloat(foundation::hash3(0, -2, 0, args.seed))
		  ),
		  spacing(args.wavelengthMeters / kCellsPerWave),
		  seed(args.seed) {}

	GroundNoise::Reader GroundNoise::reader(double northMeters) const {
		Reader out;
		out.seed = seed;
		out.fromPole = (lattice.poleMeters() - std::abs(northMeters)) / spacing;
		const std::int64_t at = lattice.rowsRound(northMeters).row;
		const std::int64_t last = std::min(at + 3, lattice.northPole());
		for (std::int64_t number = std::max(at - 2, lattice.southPole()); number <= last; ++number) {
			const double	   rowNorth = lattice.northMeters(number);
			const auto		   north = static_cast<float>((northMeters - rowNorth) / spacing);
			const std::int64_t cells = lattice.pointsIn(number);
			if (std::abs(north) >= kReachCells) {
				continue;
			}
			const double start = foundation::detail::hashToFloat(foundation::hash3(static_cast<std::int32_t>(number), -1, 0, seed));
			if (cells >= kPoleCells) {
				assert(out.rowCount < out.rows.size());
				out.rows[out.rowCount++] = {.row = number, .cells = cells, .start = start, .north = north, .slopes = {}};
				continue;
			}
			const double rowFromPole = (lattice.poleMeters() - std::abs(rowNorth)) / spacing;
			for (std::int64_t cell = 0; cell < cells; ++cell) {
				const double longitude = 2.0 * std::numbers::pi * (static_cast<double>(cell) - start) / static_cast<double>(cells);
				const Way	 way = wayAt(cell, number, seed);
				out.polePoints.push_back(
					{.x = static_cast<float>(rowFromPole * foundation::det_math::cos(longitude)),
					 .y = static_cast<float>(rowFromPole * foundation::det_math::sin(longitude)),
					 .slope = {way.east, way.north}}
				);
			}
		}
		return out;
	}

	void GroundNoise::Reader::moveTo(Row& row, std::int64_t cell) const {
		if (cell == row.cell) {
			return;
		}
		const auto slopeAt = [&](std::int64_t point) {
			const Way way = wayAt((point % row.cells + row.cells) % row.cells, row.row, seed);
			return Slope{way.east, way.north};
		};
		const auto		  count = static_cast<std::int64_t>(row.slopes.size());
		const bool		  isNext = row.cell >= 0 && cell == row.cell + 1;
		const std::int64_t from = isNext ? count - 1 : 0;
		if (isNext) {
			std::shift_left(row.slopes.begin(), row.slopes.end(), 1);
		}
		for (std::int64_t i = from; i < count; ++i) {
			row.slopes[static_cast<std::size_t>(i)] = slopeAt(cell - 1 + i);
		}
		row.cell = cell;
	}

	void GroundNoise::Reader::addRow(Row& row, std::span<const double> turns, std::span<float> out) const {
		constexpr std::size_t	   kAtOnce = 32;
		std::array<float, kAtOnce> east; // of the cell's west end
		const auto				   cells = static_cast<double>(row.cells);
		const float				   northSquared = row.north * row.north;
		for (std::size_t from = 0; from < turns.size();) {
			const auto	cell = static_cast<std::int64_t>(turns[from] * cells + row.start);
			const auto	west = static_cast<double>(cell);
			std::size_t count = 0;
			for (; count < kAtOnce && from + count < turns.size(); ++count) {
				const double past = turns[from + count] * cells + row.start - west;
				if (!(past >= 0.0 && past < 1.0)) {
					break;
				}
				east[count] = static_cast<float>(past);
			}
			moveTo(row, cell);
			float* const sums = out.data() + from;
			for (std::size_t point = 0; point < row.slopes.size(); ++point) {
				const float pointEast = static_cast<float>(point) - 1.0F;
				const float slope = row.slopes[point].east;
				const float rise = row.slopes[point].north * row.north;
				for (std::size_t i = 0; i < count; ++i) {
					const float gap = east[i] - pointEast;
					sums[i] += leftAt(gap * gap + northSquared) * (slope * gap + rise);
				}
			}
			from += count;
		}
	}

	void GroundNoise::Reader::addPolePoints(std::span<const double> turns, std::span<float> out) const {
		if (polePoints.empty()) {
			return;
		}
		for (std::size_t i = 0; i < turns.size(); ++i) {
			const double longitude = 2.0 * std::numbers::pi * turns[i];
			const auto	 x = static_cast<float>(fromPole * foundation::det_math::cos(longitude));
			const auto	 y = static_cast<float>(fromPole * foundation::det_math::sin(longitude));
			for (const PolePoint& point : polePoints) {
				const float gapX = x - point.x;
				const float gapY = y - point.y;
				out[i] += leftAt(gapX * gapX + gapY * gapY) * (point.slope.east * gapX + point.slope.north * gapY);
			}
		}
	}

	float GroundNoise::Reader::at(double turn) {
		float out = 0.0F;
		read({&turn, 1}, {&out, 1});
		return out;
	}

	void GroundNoise::Reader::read(std::span<const double> turns, std::span<float> out) {
		std::ranges::fill(out, 0.0F);
		for (std::size_t i = 0; i < rowCount; ++i) {
			addRow(rows[i], turns, out);
		}
		addPolePoints(turns, out);
		for (float& value : out) {
			value = std::clamp(value, -1.0F, 1.0F);
		}
	}

} // namespace world::globe
