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

#include "world/Biome.h"
#include "world/coordinates/WorldGrid.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace world::grove {

	inline constexpr float kFeatureMeters = 105.0F; // grove, glade, and thicket scale
	inline constexpr float kGladeSpawnMin = 0.12F;	// glade floor: fraction of base spawn chance
	inline constexpr float kGladeBandLo = 0.25F;	// raw field below this is a full glade
	inline constexpr float kGladeBandHi = 0.65F;	// density rises across the band to a stand core here
	inline constexpr float kThicketBandLo = 0.70F;	// above this thickets begin
	inline constexpr float kThicketBandHi = 0.90F;	// fully a thicket core here (rare)
	inline constexpr float kThicketTighten = 0.45F; // thicket cores pack to (1 - this) of base minDistance
	inline constexpr float kGapFeatureMeters = 22.0F; // small gaps inside a stand
	inline constexpr float kGapBandLo = 0.28F;		  // gap field below this is an open gap (about 8% of the ground)
	inline constexpr float kGapBandHi = 0.40F;		  // above this the gap field leaves density alone

	/// Smoothstep of v over [a, b], clamped to [0,1].
	[[nodiscard]] float smooth01(float a, float b, float v);

	/// Domain-warped two-octave value noise in [0,1], with features about `featureMeters` across.
	[[nodiscard]] float warpedNoise(float worldX, float worldY, float featureMeters, uint64_t seed);

	/// The lattices warpedNoise reads close round a wrapping sheet at a tenth of a cell: it reads
	/// them at 0.6 and 2.1 cells to the cell.
	inline constexpr std::int32_t kClosingMultiple = 10;

	/// warpedNoise on a sheet that wraps, read through `lattice` (WorldGrid::lattice(featureMeters,
	/// kClosingMultiple)) at a point in the sheet's nanometres: the same sums in each cell, with
	/// the cell found in integers and wrapped round the sheet.
	[[nodiscard]] float warpedNoise(const Lattice& lattice, std::int64_t xNanometers, std::int64_t yNanometers, uint64_t seed);

	/// The raw grove field at a world position: warpedNoise at kFeatureMeters.
	[[nodiscard]] float groveValue(float worldX, float worldY, uint64_t seed);

	/// 0 in normal forest, rising to 1 in a thicket core.
	[[nodiscard]] float thicketWeight(float grove);

	/// 0 in a full glade, rising to 1 at normal forest density.
	[[nodiscard]] float gladeWeight(float grove);

	/// 0 in a small gap inside a stand, rising to 1 where there is none: warpedNoise at
	/// kGapFeatureMeters through the gap band.
	[[nodiscard]] float gapWeight(float worldX, float worldY, uint64_t seed);

	/// The share of its base spawn chance spaced flora keeps at a world position whose grove field
	/// is `grove` (groveValue there): kGladeSpawnMin in a full glade or small gap, 1 in a stand.
	[[nodiscard]] float spawnScale(float grove, float worldX, float worldY, uint64_t seed);

	// The forest floor follows the canopy: its edge sits partway up the glade band, where the
	// trees have thinned to about a third of a stand's, and crosses it over a few meters; inside,
	// the loose forest near the edge carries less floor than a stand core, and the small gaps
	// stay greener.
	inline constexpr float kFloorEdgeLo = 0.36F; // grove field below this has no floor (the glade)
	inline constexpr float kFloorEdgeHi = 0.42F; // the floor's edge is complete here
	inline constexpr float kFloorLoose = 0.55F;	 // floor at the edge, against 1 where the glade band ends
	inline constexpr float kFloorInGap = 0.25F;	 // floor left in the middle of a small gap

	/// How much forest each biome carries, 0 (none: open land) to 1 (closed canopy), from the tree
	/// defs that place there (assets::canopyCoverFromDefinitions). Indexed by Biome.
	struct CanopyCover {
		std::array<float, static_cast<size_t>(Biome::Count)> byBiome{};

		[[nodiscard]] float at(Biome biome) const { return byBiome[static_cast<size_t>(biome)]; }
	};

	/// The forest floor's weight at a world position, 0 (open ground) to 1 (a stand's full
	/// floor), for a biome whose canopy cover is `cover`: exactly 0 where cover is 0 or the grove
	/// field opens a glade.
	[[nodiscard]] float canopyWeight(float worldX, float worldY, uint64_t seed, float cover);

	/// The grove field's reads on a sheet that wraps, at a point in the sheet's nanometres.
	class SheetGroveField {
	  public:
		SheetGroveField(const WorldGrid& sheet, uint64_t seed);

		[[nodiscard]] float groveValue(std::int64_t xNanometers, std::int64_t yNanometers) const;
		[[nodiscard]] float gapWeight(std::int64_t xNanometers, std::int64_t yNanometers) const;
		[[nodiscard]] float spawnScale(float grove, std::int64_t xNanometers, std::int64_t yNanometers) const;
		[[nodiscard]] float canopyWeight(std::int64_t xNanometers, std::int64_t yNanometers, float cover) const;

	  private:
		Lattice	 grove;
		Lattice	 gap;
		uint64_t seed;
	};

} // namespace world::grove
