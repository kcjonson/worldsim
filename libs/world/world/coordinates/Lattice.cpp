#include "world/coordinates/Lattice.h"

#include "world/coordinates/Nanometers.h"

#include <cassert>

#if defined(_MSC_VER) && !defined(__clang__)
	#include <intrin.h>
#endif

namespace world {

	namespace {

		using namespace nanometers;

		struct QuotientRemainder {
			std::int64_t quotient;
			std::int64_t remainder;
		};

		// a * b / divisor for non-negative a and b and a positive divisor, with a quotient that
		// fits in 64 bits: the product is held in 128.
		QuotientRemainder multiplyDivide(std::int64_t a, std::int64_t b, std::int64_t divisor) {
			assert(a >= 0 && b >= 0 && divisor > 0);
#if defined(_MSC_VER) && !defined(__clang__)
			std::uint64_t		high = 0;
			const std::uint64_t low = _umul128(static_cast<std::uint64_t>(a), static_cast<std::uint64_t>(b), &high);
			std::uint64_t		remainder = 0;
			const std::uint64_t quotient = _udiv128(high, low, static_cast<std::uint64_t>(divisor), &remainder);
			return {static_cast<std::int64_t>(quotient), static_cast<std::int64_t>(remainder)};
#else
			const unsigned __int128 product = static_cast<unsigned __int128>(a) * static_cast<unsigned __int128>(b);
			return {
				static_cast<std::int64_t>(product / static_cast<unsigned __int128>(divisor)),
				static_cast<std::int64_t>(product % static_cast<unsigned __int128>(divisor)),
			};
#endif
		}

		LatticeAxis nominalAxis(std::int64_t place, std::int64_t size) {
			const std::int64_t cell = floorDivide(place, size);
			return {.cell = cell, .remainderMeters = toMeters(place - cell * size)};
		}

	} // namespace

	Lattice::Lattice(std::int64_t nominalNanometers, std::int64_t widthNanometers, std::int64_t cellsAround)
		: nominal(nominalNanometers),
		  width(widthNanometers),
		  around(cellsAround),
		  dividesWidth(widthNanometers == 0 || cellsAround * nominalNanometers == widthNanometers) {}

	double Lattice::cellMetersEast() const {
		if (dividesWidth) {
			return toMeters(nominal);
		}
		return static_cast<double>(width) / (static_cast<double>(around) * static_cast<double>(kPerMeter));
	}

	double Lattice::cellMetersNorth() const {
		return toMeters(nominal);
	}

	std::int64_t Lattice::wrapColumn(std::int64_t column) const {
		return around != 0 ? floorModulo(column, around) : column;
	}

	LatticeAxis Lattice::column(std::int64_t xNanometers) const {
		if (width == 0) {
			return nominalAxis(xNanometers, nominal);
		}
		const std::int64_t x = floorModulo(xNanometers, width);
		if (dividesWidth) {
			return nominalAxis(x, nominal);
		}
		const QuotientRemainder split = multiplyDivide(x, around, width);
		return {
			.cell = split.quotient,
			.remainderMeters = static_cast<double>(split.remainder) / (static_cast<double>(around) * static_cast<double>(kPerMeter)),
		};
	}

	LatticeAxis Lattice::row(std::int64_t yNanometers) const {
		return nominalAxis(yNanometers, nominal);
	}

	LatticePlace Lattice::at(ChunkCoordinate chunk, std::int64_t insideXNanometers, std::int64_t insideYNanometers) const {
		return {
			.column = column(static_cast<std::int64_t>(chunk.x) * kPerChunk + insideXNanometers),
			.row = row(static_cast<std::int64_t>(chunk.y) * kPerChunk + insideYNanometers),
		};
	}

	LatticePlace Lattice::chunkOrigin(ChunkCoordinate chunk) const {
		return at(chunk, 0, 0);
	}

} // namespace world
