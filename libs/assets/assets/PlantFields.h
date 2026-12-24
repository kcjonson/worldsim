#pragma once

// The slow noises that vary plants over the ground: where trees stand close or thin out to glades (GroveField.h), and
// where old stands and young growth lie. Placement and a tree's traits read them here, by place alone.

#include "world/coordinates/WorldGrid.h"
#include "world/coordinates/WorldPoint.h"
#include "world/generation/GroveField.h"

#include <cstdint>

namespace assets {

	/// Feature size of the age field: old stands and young regrowth form patches about this wide.
	inline constexpr float kAgeFeatureMeters = 30.0F;

	class PlantFields {
	  public:
		/// `worldGrid` has to outlast it.
		PlantFields(const world::WorldGrid& worldGrid, uint64_t worldSeed);

		/// The grove field: what grove::gladeWeight and grove::thicketWeight go by.
		[[nodiscard]] float grove(world::WorldPoint point) const;
		/// One value for a whole cell, as for `age`.
		[[nodiscard]] float grove(world::WorldCell cell, world::CellSize cellSize) const;

		/// The share of its chance to grow that a spaced plant keeps at a place whose grove field is `groveThere`.
		[[nodiscard]] float spawnScale(float groveThere, world::WorldPoint point) const;

		/// The age field, distributed as grove::warpedNoise.
		[[nodiscard]] float age(world::WorldCell cell, world::CellSize cellSize) const;

	  private:
		const world::WorldGrid&		  grid;
		world::grove::SheetGroveField groves;
		world::Lattice				  ages;
		uint64_t					  ageSeed;
	};

} // namespace assets
