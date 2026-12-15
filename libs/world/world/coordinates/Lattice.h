#pragma once

// A square lattice of noise or hash cells on a sheet, from WorldGrid::lattice
// (docs/technical/world-coordinates.md section 8). On the planet's main sheet a lattice has a
// whole number of cells around, so it closes on itself at the wrap; on the landing-laid sheet
// it is the nominal cell size from the landing, the arithmetic generation has always used.
//
// A place on a lattice is an integer cell and how far into it, worked in 64-bit integers from
// the sheet's nanometres, so it is the same arithmetic at every distance from zero. Nothing is
// handed a lattice coordinate as one float.

#include "world/chunk/ChunkCoordinate.h"

#include <cstdint>

namespace world {

	struct LatticeAxis {
		std::int64_t cell = 0;			  // on a wrapping sheet a column is in 0 up to cellsAround()
		double		 remainderMeters = 0; // how far into the cell, 0 up to the cell's size on this axis

		bool operator==(const LatticeAxis&) const = default;
	};

	struct LatticePlace {
		LatticeAxis column;
		LatticeAxis row;

		bool operator==(const LatticePlace&) const = default;
	};

	class Lattice {
	  public:
		// Cells around the main sheet, or 0 on a sheet that does not wrap.
		std::int64_t cellsAround() const { return around; }
		double		 cellMetersEast() const;
		double		 cellMetersNorth() const;

		// A column brought into 0 up to cellsAround() on a wrapping sheet; unchanged otherwise.
		std::int64_t wrapColumn(std::int64_t column) const;

		// x and y in nanometres from the sheet's zero. On a wrapping sheet x is taken round the
		// sheet first, so x and x plus the width are the same place.
		LatticeAxis column(std::int64_t xNanometers) const;
		LatticeAxis row(std::int64_t yNanometers) const;

		// A place given as a chunk and nanometres from its south-west corner; the offset may
		// reach past the chunk.
		LatticePlace at(ChunkCoordinate chunk, std::int64_t insideXNanometers, std::int64_t insideYNanometers) const;

		// Where a chunk's south-west corner falls on the lattice: the cell origin and remainder a
		// caller that steps inside the chunk (a shader, a per-chunk grid) starts from.
		LatticePlace chunkOrigin(ChunkCoordinate chunk) const;

	  private:
		friend class WorldGrid;

		Lattice(std::int64_t nominalNanometers, std::int64_t widthNanometers, std::int64_t cellsAround);

		std::int64_t nominal; // the cell size north to south, and east to west where nothing wraps
		std::int64_t width;	  // the sheet's width when it wraps, else 0
		std::int64_t around;
		bool		 dividesWidth; // whether cells of the nominal size close round the sheet as they are
	};

} // namespace world
