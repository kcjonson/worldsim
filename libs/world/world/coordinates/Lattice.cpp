#include "world/coordinates/Lattice.h"

#include "world/coordinates/Nanometers.h"

#include <worldgen/grid/WrappedLattice.h>

namespace world {

	namespace {

		using namespace nanometers;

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
		const worldgen::QuotientRemainder split = worldgen::multiplyDivide(x, around, width);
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
			.column = column(static_cast<std::int64_t>(chunk.column()) * kPerChunk + insideXNanometers),
			.row = row(static_cast<std::int64_t>(chunk.row()) * kPerChunk + insideYNanometers),
		};
	}

	LatticePlace Lattice::chunkOrigin(ChunkCoordinate chunk) const {
		return at(chunk, 0, 0);
	}

} // namespace world
