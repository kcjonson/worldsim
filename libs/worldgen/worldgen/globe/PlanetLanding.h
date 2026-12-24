#pragma once

#include "PlanetWater.h"

#include "worldgen/sampling/LandingSite.h"
#include "worldgen/sampling/SpawnSite.h"

#include <globe/Place.h>

#include <vector>

// Where a colony lands (docs/technical/landing-sites.md), by places on the globe. The rules, the ratings, and their names are
// those of sampling/LandingSite.h and SpawnSite.h.

namespace worldgen::globe {

	struct WatersideDrop {
		geometry::globe::Place place;
		SpawnWater			   water = SpawnWater::None; // the nearest. None where there is none in reach
		float				   waterDistanceMeters = 0.0F;

		// Dry ground kLandingWaterDistanceMeters from its water. Without it, the place is the farthest from water there is.
		bool clear = false;
	};

	// The dry spot nearest `origin` that is the right way from the nearest water of any kind, by a river before a lake and a
	// lake before the sea. The origin itself where no water is in reach.
	WatersideDrop
	findWatersideDrop(const PlanetWater& water, const geometry::globe::Place& origin, double searchRadiusMeters = kSpawnSearchRadiusMeters);

	struct Landing {
		geometry::globe::Place origin;
		TileId				   tile = kInvalidTile; // the one the origin is in
		FreshWaterFeature	   feature = FreshWaterFeature::None;
		WatersideDrop		   drop;
		TileAssessment		   assessment;

		bool recommended() const { return feature != FreshWaterFeature::None && assessment.meetsBar(); }
	};

	// A pick names its tile and the ones round it. The origin goes to the first spot there with a clear drop by fresh water:
	// the tile's own river, a lake beside it, then a neighbour's river. It stays at the pick where there is none. The origin of
	// a landing, picked, gives the same landing.
	Landing resolveLanding(const PlanetWater& water, const BiomeProvisionTable& provisions, const geometry::globe::Place& pick);

	// The best places to start, best first, all recommended() and apart from each other. The same planet gives the same ones.
	// See findSuggestedLandingSites.
	std::vector<Landing>
	findSuggestedLandings(const PlanetWater& water, const BiomeProvisionTable& provisions, const SuggestedSiteQuery& query);

} // namespace worldgen::globe
