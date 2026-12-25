#include "GroundNoise.h"

#include <math/DeterministicMath.h>
#include <random/HashNoise.h>

#include <cassert>
#include <cmath>
#include <numbers>
#include <tuple>
#include <utility>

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
		inline float leftAt(float squared) {
			const float past = 1.0F - squared * kPerReachSquared;
			const float left = past > 0.0F ? past : 0.0F;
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
		moveTo(out, northMeters);
		return out;
	}

	void GroundNoise::moveTo(Reader& out, double northMeters) const {
		std::array<Reader::Row, Reader::kMostRows> before;
		const std::size_t						   beforeCount = std::exchange(out.rowCount, 0);
		std::swap(before, out.rows);
		out.polePoints.clear();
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
				Reader::Row& row = out.rows[out.rowCount++];
				const auto	 known =
					std::ranges::find(before.begin(), before.begin() + static_cast<std::ptrdiff_t>(beforeCount), number, &Reader::Row::row);
				if (known != before.begin() + static_cast<std::ptrdiff_t>(beforeCount)) {
					row = std::move(*known);
				}
				row.row = number;
				row.cells = cells;
				row.start = start;
				row.north = north;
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
	}

	GroundNoise::Reader::Slope GroundNoise::Reader::slopeAt(Row& row, std::int64_t point) const {
		const std::int64_t place = point - row.knownFrom;
		const auto		   count = static_cast<std::int64_t>(row.known.size());
		if (place >= 0 && place < count) {
			return row.known[static_cast<std::size_t>(place)];
		}
		const Way	way = wayAt((point % row.cells + row.cells) % row.cells, row.row, seed);
		const Slope out{way.east, way.north};
		if (count == 0) {
			row.knownFrom = point;
		}
		if (count == 0 || place == count) {
			row.known.push_back(out);
		}
		return out;
	}

	void GroundNoise::Reader::moveTo(Row& row, std::int64_t cell) const {
		if (cell == row.cell) {
			return;
		}
		const auto		   count = static_cast<std::int64_t>(row.slopes.size());
		const bool		   isNext = row.cell >= 0 && cell == row.cell + 1;
		const std::int64_t from = isNext ? count - 1 : 0;
		if (isNext) {
			std::shift_left(row.slopes.begin(), row.slopes.end(), 1);
		}
		for (std::int64_t i = from; i < count; ++i) {
			row.slopes[static_cast<std::size_t>(i)] = slopeAt(row, cell - 1 + i);
		}
		row.cell = cell;
	}

	void GroundNoise::Reader::addRow(Row& row, std::span<const double> turns, std::span<float> out) const {
		// A few places at a time go through one loop for each of the points that reach them, whichever cells they are in: a cell
		// has too few places for a loop of its own to be worth it.
		constexpr std::size_t kAtOnce = 32;
		constexpr std::size_t kPoints = std::tuple_size_v<decltype(row.slopes)>;
		using Values = std::array<float, kAtOnce>;
		Values							  past; // the cell's west end
		std::array<Values, kPoints>		  slopes;
		std::array<Values, kPoints>		  norths;
		std::array<std::int32_t, kAtOnce> inCells; // a row has under 2^31 of them
		Values							  sums;
		const auto						  cells = static_cast<double>(row.cells);
		const double					  start = row.start;
		const float						  north = row.north;
		const float						  northSquared = north * north;
		for (std::size_t from = 0; from < turns.size(); from += kAtOnce) {
			const std::size_t	count = std::min(kAtOnce, turns.size() - from);
			const double* const places = turns.data() + from;
			for (std::size_t i = 0; i < count; ++i) {
				const double at = places[i] * cells + start;
				inCells[i] = static_cast<std::int32_t>(at);
				past[i] = static_cast<float>(at - static_cast<double>(inCells[i]));
			}
			for (std::size_t i = 0; i < count;) {
				const std::int32_t cell = inCells[i];
				moveTo(row, cell);
				const auto [first, second, third, fourth] = row.slopes;
				for (; i < count && inCells[i] == cell; ++i) {
					slopes[0][i] = first.east;
					slopes[1][i] = second.east;
					slopes[2][i] = third.east;
					slopes[3][i] = fourth.east;
					norths[0][i] = first.north;
					norths[1][i] = second.north;
					norths[2][i] = third.north;
					norths[3][i] = fourth.north;
				}
			}
			std::copy_n(out.data() + from, count, sums.begin());
			for (std::size_t point = 0; point < kPoints; ++point) {
				const float	  pointEast = static_cast<float>(point) - 1.0F;
				const Values& slope = slopes[point];
				const Values& northward = norths[point];
				for (std::size_t i = 0; i < count; ++i) {
					const float gap = past[i] - pointEast;
					sums[i] += leftAt(gap * gap + northSquared) * (slope[i] * gap + northward[i] * north);
				}
			}
			std::copy_n(sums.begin(), count, out.data() + from);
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
