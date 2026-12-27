#pragma once

// DrawingAids
//
// The player's drawing helpers as the snap engine reads them (building-construction
// D12, D14): which helpers are on. Plain data; the app fills it from the player's Drawing
// Settings and tests fill their own, so the engine never reads a setting itself. Display-only settings (guide distances, the
// angle readout, the key guide) stay with the app.

namespace construction {

	struct DrawingAids {
		bool  angleSteps = false;
		bool  guidesFromShape = false;
		bool  alignToExistingBuildings = false;
		bool  guidesFromNorthAndSouth = false;
		bool  guideCrossings = false;
		bool  commonLengths = false;
		bool  roundLengths = false;

		bool operator==(const DrawingAids&) const = default;
	};

} // namespace construction
