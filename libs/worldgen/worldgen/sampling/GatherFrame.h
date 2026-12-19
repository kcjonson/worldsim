#pragma once

// The frame a river or pond gather hands its points out in (docs/technical/world-coordinates.md section 8):
// metres east and north of a whole-metre sheet point, on the main sheet the asking chunk's corner. On a
// sheet that wraps a segment or pond is worked out relative to a sheet point of its own (its upstream tile,
// its lattice cell), kept on a grid fine enough to hold it and coarse enough that a whole-metre shift of
// it is exact in a double, and then moved into the frame by whole metres. Two frames that gather it hold
// it to the bit, the whole metres between them apart.

#include <cmath>
#include <cstdint>

namespace worldgen {

	struct GatherFrame {
		std::int64_t eastMeters = 0;
		std::int64_t northMeters = 0;
	};

	// A length kept to 2^-30 m (under a nanometre). A double holds 53 bits, so the sum of such a length
	// and a whole number of metres is exact while it stays under 2^23 m (8,388 km), far past any gather.
	[[nodiscard]] inline double onShiftGrid(double meters) {
		constexpr double kSteps = 1073741824.0; // 2^30
		return std::round(meters * kSteps) / kSteps;
	}

	// The whole metres from `frame` to `anchor` on one axis, taken round a sheet `widthMeters` wide (whole
	// metres) to the copy nearest `nearMeters`, itself measured from the frame.
	[[nodiscard]] inline double wholeMetersToCopyNear(double anchorMeters, double frameMeters, double widthMeters, double nearMeters) {
		const double fromFrame = anchorMeters - frameMeters;
		return fromFrame - widthMeters * std::floor((fromFrame - nearMeters) / widthMeters + 0.5);
	}

} // namespace worldgen
