#pragma once

#include "LandingRules.h"

#include <globe/Place.h>

// Where a colony lands (docs/technical/landing-sites.md), by places on the globe. world/planet/LandingSearch.h finds it, on the
// ground that the game makes.

namespace worldgen::globe {

	struct WatersideDrop {
		geometry::globe::Place place;
		SpawnWater			   water = SpawnWater::None; // the nearest. None beside a pond or a wetland, or with none in reach
		float				   waterDistanceMeters = 0.0F;

		// Dry ground kLandingWaterDistanceMeters from its water, and no nearer to any other.
		bool clear = false;
	};

	struct Landing {
		geometry::globe::Place origin;
		TileId				   tile = kInvalidTile; // whose ground it is
		FreshWaterFeature	   feature = FreshWaterFeature::None;
		WatersideDrop		   drop;
		TileAssessment		   assessment;
		bool				   refused = false; // within kUnbuildablePoleMeters of a pole: the origin is the pick, with no drop

		bool recommended() const { return feature != FreshWaterFeature::None && assessment.meetsBar(); }
	};

} // namespace worldgen::globe
