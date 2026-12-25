#pragma once

// The grove field: low-frequency, domain-warped value noise in [0,1] that varies
// "spaced" flora (trees) so a forest reads as dense stands with rare open glades and
// rare extra-dense thickets, rather than an even orchard. A pure function of world
// position and seed, so it is continuous across chunk seams. Placement thins its low
// tail to glades (spawn chance) and tightens spacing in its high tail (thickets); the
// broad middle is normal forest, densest toward its high end. The same noise at about a
// fifth of the size opens small gaps inside stands, and per-tree traits read it at another
// size for the age field.
//
// The canopy weight reads the same terms for the ground: the forest floor (litter and
// shade) lies where the trees stand, so trees and floor agree by construction.

#include "world/coordinates/WorldGrid.h"
#include "world/generation/GroveShape.h"

#include <cstdint>

namespace world::grove {

	/// The lattices warpedNoise reads close round the sheet at a tenth of a cell: it reads them at
	/// 0.6 and 2.1 cells to the cell.
	inline constexpr std::int32_t kClosingMultiple = 10;

	/// Domain-warped two-octave value noise in [0,1], read through `lattice`
	/// (WorldGrid::lattice(featureMeters, kClosingMultiple)), whose cells are the features, at a point
	/// in the sheet's nanometres: the cell found in integers and wrapped round the sheet.
	[[nodiscard]] float warpedNoise(const Lattice& lattice, std::int64_t xNanometers, std::int64_t yNanometers, uint64_t seed);

	/// The grove field's reads on a sheet, at a point in the sheet's nanometres.
	class SheetGroveField {
	  public:
		SheetGroveField(const WorldGrid& sheet, uint64_t seed);

		/// The raw grove field: warpedNoise at kFeatureMeters.
		[[nodiscard]] float groveValue(std::int64_t xNanometers, std::int64_t yNanometers) const;
		/// 0 in a small gap inside a stand, rising to 1 where there is none: warpedNoise at
		/// kGapFeatureMeters through the gap band.
		[[nodiscard]] float gapWeight(std::int64_t xNanometers, std::int64_t yNanometers) const;
		/// The share of its base spawn chance spaced flora keeps at a point whose grove field is
		/// `grove` (groveValue there): kGladeSpawnMin in a full glade or small gap, 1 in a stand.
		[[nodiscard]] float spawnScale(float grove, std::int64_t xNanometers, std::int64_t yNanometers) const;
		/// The forest floor's weight, 0 (open ground) to 1 (a stand's full floor), for a biome whose
		/// canopy cover is `cover`: exactly 0 where cover is 0 or the grove field opens a glade.
		[[nodiscard]] float canopyWeight(std::int64_t xNanometers, std::int64_t yNanometers, float cover) const;

	  private:
		Lattice	 grove;
		Lattice	 gap;
		uint64_t seed;
	};

} // namespace world::grove
