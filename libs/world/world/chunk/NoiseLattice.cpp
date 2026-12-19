#include "world/chunk/NoiseLattice.h"

#include "world/coordinates/Nanometers.h"

namespace world {

	NoiseOctaveGrid::NoiseOctaveGrid(const Args& args) {
		int64_t firstX = 0;
		int64_t firstY = 0;
		columns = fillAxis(args, true, firstX);
		rows = fillAxis(args, false, firstY);
		cornersWide = columns.back().cell + 2;
		const int32_t cornersHigh = rows.back().cell + 2;
		gradients.resize(static_cast<size_t>(cornersWide) * static_cast<size_t>(cornersHigh) * 2);
		for (int32_t cy = 0; cy < cornersHigh; ++cy) {
			for (int32_t cx = 0; cx < cornersWide; ++cx) {
				float		   gz = 0.0F;
				const size_t   k = (static_cast<size_t>(cy) * static_cast<size_t>(cornersWide) + static_cast<size_t>(cx)) * 2;
				const uint32_t h = foundation::hash3(
					static_cast<int32_t>(args.lattice.wrapColumn(firstX + cx)), static_cast<int32_t>(firstY + cy), 0, args.seed
				);
				foundation::detail::gradient(h, gradients[k], gradients[k + 1], gz);
			}
		}
	}

	std::vector<NoiseOctaveGrid::Axis> NoiseOctaveGrid::fillAxis(const Args& args, bool east, int64_t& firstCell) {
		using namespace nanometers;
		const Lattice&	  lattice = args.lattice;
		// The phase moves every sample before it is split into a cell and the meters into it. On the
		// landing-laid sheet a sample is whole meters, so that is the cell and remainder the whole
		// meters gave with the phase added after.
		const int64_t	  origin = static_cast<int64_t>(east ? args.chunk.column() : args.chunk.row()) * kPerChunk +
								   (east ? args.offsetX : args.offsetY) * kPerMeter + fromMeters(static_cast<double>(args.phaseM));
		const auto		  axisAt = [&](int64_t place) { return east ? lattice.column(place) : lattice.row(place); };
		const float		  inverse = 1.0F / static_cast<float>(east ? lattice.cellMetersEast() : lattice.cellMetersNorth());
		std::vector<Axis> axis(static_cast<size_t>(args.side));
		firstCell = axisAt(origin).cell;
		for (int32_t t = 0; t < args.side; ++t) {
			const LatticeAxis at = axisAt(origin + static_cast<int64_t>(t) * args.stepM * kPerMeter);
			// A grid is far narrower than the sheet, so a cell past the wrap is just past the last.
			const int64_t	  cell = east && lattice.cellsAround() != 0 ? floorModulo(at.cell - firstCell, lattice.cellsAround())
																	  : at.cell - firstCell;
			const float		  f = static_cast<float>(at.remainderMeters) * inverse;
			axis[static_cast<size_t>(t)] = {
				.cell = static_cast<int32_t>(cell),
				.f = f,
				.u = foundation::detail::quintic(f),
			};
		}
		return axis;
	}

} // namespace world
