#include "world/rendering/TileNoiseLattices.h"

#include "world/coordinates/Nanometers.h"

#include <cassert>
#include <cmath>

namespace worldview {

	namespace {

		using world::nanometers::floorDivide;
		using world::nanometers::floorModulo;
		using world::nanometers::fromMeters;
		using world::nanometers::kPerMeter;

		struct WholeMeterAxis {
			std::int32_t cell;
			std::int32_t remainder;
		};

		WholeMeterAxis wholeMeters(const world::LatticeAxis& axis) {
			const auto remainder = static_cast<std::int32_t>(std::lround(axis.remainderMeters));
			assert(static_cast<double>(remainder) == axis.remainderMeters && "a warp cell is whole meters");
			// A shader's int holds the cell's low 32 bits, which is all its hash reads.
			return {static_cast<std::int32_t>(axis.cell), remainder};
		}

		std::int32_t cellsAround(const world::Lattice& lattice) {
			return static_cast<std::int32_t>(lattice.cellsAround());
		}

		// An integer vector over a power of five: an octave's lattice coordinate of a whole cell
		// of the base lattice, kept exact through the turns.
		struct ExactVector {
			std::int64_t x;
			std::int64_t y;
			std::int64_t denominator;
		};

		// water.glsl's octave step p = mat2(0.8, 0.6, -0.6, 0.8) * p * 2: (0.8 x - 0.6 y, 0.6 x + 0.8 y)
		// doubled, which is (4 x - 3 y, 3 x + 4 y) * 2 / 5.
		ExactVector nextOctave(const ExactVector& v) {
			return {2 * (4 * v.x - 3 * v.y), 2 * (3 * v.x + 4 * v.y), v.denominator * 5};
		}

		glm::dvec2 nextOctave(glm::dvec2 v) {
			return {2.0 * (0.8 * v.x - 0.6 * v.y), 2.0 * (0.6 * v.x + 0.8 * v.y)};
		}

		struct Split {
			std::int64_t cell;
			double		 fraction;
		};

		// numerator / denominator + extra as a whole cell and how far into it.
		Split split(std::int64_t numerator, std::int64_t denominator, double extra) {
			const std::int64_t quotient = floorDivide(numerator, denominator);
			const double	   rest =
				static_cast<double>(numerator - quotient * denominator) / static_cast<double>(denominator) + extra;
			const double whole = std::floor(rest);
			return {quotient + static_cast<std::int64_t>(whole), rest - whole};
		}

	} // namespace

	LandWarpOrigin landWarpOrigin(
		const world::WorldGrid& grid, world::ChunkCoordinate chunk, std::int32_t fineWavelengthM, std::int32_t lowWavelengthM
	) {
		const world::Lattice fine = grid.lattice(fineWavelengthM);
		const world::Lattice low = grid.lattice(lowWavelengthM);
		assert(fine.cellMetersEast() == fineWavelengthM && low.cellMetersEast() == lowWavelengthM && "a warp wavelength divides the sheet");
		const world::LatticePlace fineCorner = fine.chunkOrigin(chunk);
		const world::LatticePlace lowCorner = low.chunkOrigin(chunk);
		const WholeMeterAxis	  fineX = wholeMeters(fineCorner.column);
		const WholeMeterAxis	  fineY = wholeMeters(fineCorner.row);
		const WholeMeterAxis	  lowX = wholeMeters(lowCorner.column);
		const WholeMeterAxis	  lowY = wholeMeters(lowCorner.row);
		return {
			.cell = {fineX.cell, fineY.cell, lowX.cell, lowY.cell},
			.remainder = {fineX.remainder, fineY.remainder, lowX.remainder, lowY.remainder},
			.cellsAround = {cellsAround(fine), cellsAround(low)},
		};
	}

	GroundHexOrigin groundHexOrigin(const world::WorldGrid& grid, world::ChunkCoordinate chunk) {
		const std::int32_t column = grid.wraps() ? static_cast<std::int32_t>(floorModulo(chunk.column(), grid.columnsAround())) : chunk.column();
		return {
			.cell = {kGroundHexColumns * column - kGroundHexRows / 2 * chunk.row(), kGroundHexRows * chunk.row()},
			.columnsAround = grid.wraps() ? kGroundHexColumns * grid.columnsAround() : 0,
		};
	}

	WaterNoiseOrigins
	waterNoiseOrigins(const world::WorldGrid& grid, world::ChunkCoordinate chunk, const WaterNoiseLook& look, double seconds) {
		WaterNoiseOrigins origins;
		for (std::size_t noise = 0; noise < kWaterNoiseCount; ++noise) {
			const world::Lattice	  lattice = grid.lattice(look.wavelengthM[noise], kWaterNoiseClosing);
			const world::LatticePlace corner = lattice.chunkOrigin(chunk);
			const double			  cellEast = lattice.cellMetersEast();
			const double			  cellNorth = lattice.cellMetersNorth();
			origins.cellsPerMeter[noise] = {static_cast<float>(1.0 / cellEast), static_cast<float>(1.0 / cellNorth)};

			// The corner's coordinate on the base lattice is a whole cell, exact, plus a small
			// double: how far into the cell, and how far the noise has drifted.
			ExactVector whole{corner.column.cell, corner.row.cell, 1};
			ExactVector period{lattice.cellsAround(), 0, 1};
			glm::dvec2	rest{
				 corner.column.remainderMeters / cellEast + static_cast<double>(look.driftCellsPerSecond[noise].x) * seconds,
				 corner.row.remainderMeters / cellNorth + static_cast<double>(look.driftCellsPerSecond[noise].y) * seconds,
			 };
			for (std::int32_t octave = 0; octave < kWaterNoiseOctaves[noise]; ++octave) {
				const Split x = split(whole.x, whole.denominator, rest.x);
				const Split y = split(whole.y, whole.denominator, rest.y);
				assert(period.x % period.denominator == 0 && period.y % period.denominator == 0 && "the octaves close round the sheet");
				std::int64_t periodX = period.x / period.denominator;
				std::int64_t periodY = period.y / period.denominator;
				if (periodX < 0) {
					periodX = -periodX;
					periodY = -periodY;
				}
				// Taken round the sheet so the column is in 0 up to the period: the chunks either
				// side of the seam meridian hash the same cells.
				const std::int64_t turns = periodX != 0 ? floorDivide(x.cell, periodX) : 0;
				const auto		   slot = static_cast<std::size_t>(kWaterNoiseFirstOctave[noise] + octave);
				origins.cell[slot] = {
					static_cast<std::int32_t>(x.cell - turns * periodX),
					static_cast<std::int32_t>(y.cell - turns * periodY),
					static_cast<std::int32_t>(periodX),
					static_cast<std::int32_t>(periodY),
				};
				origins.fraction[slot] = {static_cast<float>(x.fraction), static_cast<float>(y.fraction)};
				whole = nextOctave(whole);
				period = nextOctave(period);
				rest = nextOctave(rest);
			}
		}
		return origins;
	}

	GroundcoverCell groundcoverVariantCell(const world::WorldGrid& grid, world::ChunkCoordinate chunk, glm::vec2 metersInChunk) {
		const world::Lattice	  quarters = grid.lattice(0.25);
		const world::LatticePlace place = quarters.at(chunk, fromMeters(metersInChunk.x), fromMeters(metersInChunk.y));
		return {place.column.cell, place.row.cell};
	}

} // namespace worldview
