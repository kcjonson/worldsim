#pragma once

// The frame a river or pond gather hands its points out in (docs/technical/world-coordinates.md section 8):
// metres east and north of a whole-metre sheet point, on the main sheet the asking chunk's corner. On a
// sheet that wraps a segment or pond is worked out relative to a sheet point of its own (its upstream tile,
// its lattice cell), kept on the shift grid (geometry/core/ShiftGrid.h), and then moved into the frame by
// whole metres. Two frames that gather it hold it to the bit, the whole metres between them apart.

#include <core/ShiftGrid.h>

#include <cassert>
#include <cmath>
#include <cstdint>

namespace worldgen {

	struct GatherFrame {
		std::int64_t eastMeters = 0;
		std::int64_t northMeters = 0;
	};

	// The whole metres from `frame` to `anchor` on one axis, taken round a sheet `widthMeters` wide (whole
	// metres) to the copy nearest `nearMeters`, itself measured from the frame.
	[[nodiscard]] inline double wholeMetersToCopyNear(double anchorMeters, double frameMeters, double widthMeters, double nearMeters) {
		assert(widthMeters == std::floor(widthMeters));
		const double fromFrame = anchorMeters - frameMeters;
		return fromFrame - widthMeters * std::floor((fromFrame - nearMeters) / widthMeters + 0.5);
	}

} // namespace worldgen
