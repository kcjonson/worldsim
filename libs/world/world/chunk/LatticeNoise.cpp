#include "world/chunk/LatticeNoise.h"

#include <cassert>
#include <cmath>

namespace world {

	namespace {

		std::int64_t floorDivide(std::int64_t value, std::int64_t divisor) {
			const std::int64_t quotient = value / divisor;
			return (value % divisor != 0 && value < 0) ? quotient - 1 : quotient;
		}

		LatticeCoordinate carried(std::int64_t cell, float fraction) {
			const float		  whole = std::floor(fraction);
			LatticeCoordinate at{cell + static_cast<std::int64_t>(whole), fraction - whole};
			// A remainder a hair under 1 can round up to 1 in float.
			if (at.fraction >= 1.0F) {
				at.fraction = 0.0F;
				++at.cell;
			}
			return at;
		}

	} // namespace

	LatticeCoordinate latticeEast(const Lattice& lattice, std::int64_t xNanometers) {
		const LatticeAxis axis = lattice.column(xNanometers);
		return carried(axis.cell, static_cast<float>(axis.remainderMeters / lattice.cellMetersEast()));
	}

	LatticeCoordinate latticeNorth(const Lattice& lattice, std::int64_t yNanometers) {
		const LatticeAxis axis = lattice.row(yNanometers);
		return carried(axis.cell, static_cast<float>(axis.remainderMeters / lattice.cellMetersNorth()));
	}

	LatticeCoordinate scaledCoordinate(LatticeCoordinate at, std::int64_t numerator, std::int64_t denominator, float offset) {
		assert(numerator > 0 && denominator > 0);
		const std::int64_t scaled = at.cell * numerator;
		const std::int64_t whole = floorDivide(scaled, denominator);
		const auto		   left = static_cast<float>(scaled - whole * denominator);
		const float		   fraction = left / static_cast<float>(denominator) +
							   at.fraction * (static_cast<float>(numerator) / static_cast<float>(denominator)) + offset;
		return carried(whole, fraction);
	}

	LatticeCoordinate movedCoordinate(LatticeCoordinate at, float cells) {
		return carried(at.cell, at.fraction + cells);
	}

	std::int64_t wrappedColumn(std::int64_t column, std::int64_t cellsAround) {
		if (cellsAround == 0) {
			return column;
		}
		const std::int64_t reduced = column % cellsAround;
		return reduced < 0 ? reduced + cellsAround : reduced;
	}

	// gradientNoise2PairCell's expressions in its order, with the east corners at a column of their own.
	foundation::NoisePair
	wrappedPairCell(std::int64_t column, std::int32_t row, float fractionX, float fractionY, std::uint32_t seed, std::int64_t cellsAround) {
		namespace detail = foundation::detail;
		const auto	west = static_cast<std::int32_t>(wrappedColumn(column, cellsAround));
		const auto	east = static_cast<std::int32_t>(wrappedColumn(column + 1, cellsAround));
		const float ux = detail::quintic(fractionX);
		const float uy = detail::quintic(fractionY);

		auto dots = [](std::uint32_t h, float dx, float dy) -> foundation::NoisePair {
			float gx{};
			float gy{};
			float gz{};
			detail::gradient(h, gx, gy, gz);
			const float first = gx * dx + gy * dy + gz * 0.0F;
			detail::gradient(h >> 4U, gx, gy, gz);
			return {first, gx * dx + gy * dy + gz * 0.0F};
		};

		const foundation::NoisePair g00 = dots(foundation::hash3(west, row, 0, seed), fractionX, fractionY);
		const foundation::NoisePair g10 = dots(foundation::hash3(east, row, 0, seed), fractionX - 1.0F, fractionY);
		const foundation::NoisePair g01 = dots(foundation::hash3(west, row + 1, 0, seed), fractionX, fractionY - 1.0F);
		const foundation::NoisePair g11 = dots(foundation::hash3(east, row + 1, 0, seed), fractionX - 1.0F, fractionY - 1.0F);

		auto blend = [ux, uy](float v00, float v10, float v01, float v11) {
			const float x0 = detail::lerp(v00, v10, ux);
			const float x1 = detail::lerp(v01, v11, ux);
			return detail::lerp(x0, x1, uy);
		};
		return {blend(g00.first, g10.first, g01.first, g11.first), blend(g00.second, g10.second, g01.second, g11.second)};
	}

	float latticeFractalNoise(
		const Lattice& lattice,
		std::int64_t   xNanometers,
		std::int64_t   yNanometers,
		std::uint32_t  seed,
		int			   octaves,
		float		   gain
	) {
		const LatticeCoordinate east = latticeEast(lattice, xNanometers);
		const LatticeCoordinate north = latticeNorth(lattice, yNanometers);
		float					value = 0.0F;
		float					amplitude = 1.0F;
		float					maxAmp = 0.0F;
		for (int i = 0; i < octaves; ++i) {
			const std::int64_t					   cells = std::int64_t{1} << i;
			const foundation::detail::OctaveOffset offset = foundation::detail::octaveOffset(i);
			const LatticeCoordinate				   x = scaledCoordinate(east, cells, 1, offset.x);
			const LatticeCoordinate				   y = scaledCoordinate(north, cells, 1, offset.y);
			const foundation::NoisePair			   n = wrappedPairCell(
				   x.cell,
				   static_cast<std::int32_t>(y.cell),
				   x.fraction,
				   y.fraction,
				   seed + static_cast<std::uint32_t>(i),
				   lattice.cellsAround() * cells
			   );
			value += n.first * amplitude;
			maxAmp += amplitude;
			amplitude *= gain;
		}
		return maxAmp > 0.0F ? value / maxAmp : 0.0F;
	}

} // namespace world
