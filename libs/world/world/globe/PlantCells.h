#pragma once

#include "GroundChunks.h"
#include "RowLattice.h"

#include <globe/Place.h>

#include <cstdint>
#include <vector>

namespace world::globe {

	// The spots where a plant may try to grow: one in each cell of a lattice of rows, at a place in the cell that its own roll
	// gives it. All cells are about `spacingMeters` each way, so there are as many to the hectare everywhere. A spot is a
	// function of its cell and the seed, and belongs to the one chunk it is in, however the chunks lie over the cells.
	class PlantCells {
	  public:
		struct Args {
			const GroundChunks& chunks;
			double				spacingMeters = 1.0;
			std::uint64_t		seed = 0; // a different one for each kind of plant

			// The most chance that any ground gives a plant of the kind to start. The cells whose chance can't come under it
			// are passed over before anything else is worked out for them.
			double mostChance = 1.0;
		};
		explicit PlantCells(const Args& args);

		struct Spot {
			geometry::globe::Place place;
			std::uint64_t		   roll;   // the cell's own, for whatever else is drawn there
			double				   chance; // from 0 to 1: a plant starts where it is under what the ground gives
			std::uint32_t		   number; // no other spot of its chunk has it. Under 2^20 for cells of 1 m, 2^16 for 4 m
		};
		std::vector<Spot> in(ChunkName name) const;

		// The spots of the chunks round one, as they give them themselves: all within `meters` of its border, and some
		// further out, a cell or two by a side and half as far again by a corner. It costs about what the strip's share of a chunk does.
		struct SpotBeyond {
			ChunkName chunk;
			Spot	  spot;
		};
		std::vector<SpotBeyond> beyond(ChunkName name, double meters) const;

	  private:
		// The cells a chunk's spots can be in.
		struct Box {
			std::int64_t firstRow = 0;
			std::int64_t lastRow = 0;
			std::int64_t widest = 0; // the most cells it has in a row
		};
		struct Cell {
			std::int64_t  row = 0;
			std::int64_t  number = 0; // in the row
			std::int64_t  inRow = 0;
			std::uint64_t roll = 0;
			double		  chance = 0.0;
		};
		Box			  boxOf(ChunkName name) const;
		std::int64_t  cellsIn(std::int64_t row) const;
		std::int64_t  firstCell(ChunkName name, std::int64_t row) const;
		std::uint32_t numberOf(ChunkName name, const Box& box, const Cell& cell) const;

		geometry::globe::Place placeIn(const Cell& cell) const;

		// Calls `visit` with every cell whose spot can be within `meters` of a chunk and whether it is sure to be inside, all
		// but those that are when `isInsideToo` is false.
		template <typename Visit>
		void each(ChunkName name, double meters, bool isInsideToo, const Visit& visit) const;

		const GroundChunks& chunks;
		RowLattice			cells;
		std::uint64_t		seed;
		double				mostChance;
	};

} // namespace world::globe
