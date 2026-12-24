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
		};
		explicit PlantCells(const Args& args);

		struct Spot {
			geometry::globe::Place place;
			std::uint64_t		   roll; // the cell's own, for whatever else is drawn there
		};
		std::vector<Spot> in(ChunkName name) const;

	  private:
		const GroundChunks& chunks;
		RowLattice			cells;
		std::uint64_t		seed;
	};

} // namespace world::globe
