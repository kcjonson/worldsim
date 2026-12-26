#pragma once

#include "PlanetGround.h"

#include <globe/Place.h>
#include <worldgen/globe/PlanetLanding.h>

#include <optional>
#include <stop_token>
#include <vector>

// Finds where a colony lands (docs/technical/landing-sites.md), on the ground the crew will stand on: the chunks round a spot
// are made for it. That takes some tens of milliseconds a spot, so none of this is for the main thread.

namespace world {

	// The dry spot nearest `origin` that is the right way from the nearest water of any kind, by a river before a lake and a
	// lake before the sea. With none of those in reach it is the origin, or the nearest spot clear of ponds and wetlands.
	// Empty where all the ground is under water, or too near a pole.
	std::optional<worldgen::globe::WatersideDrop> findWatersideDrop(
		const PlanetGround&			  ground,
		const geometry::globe::Place& origin,
		double						  searchRadiusMeters = worldgen::kSpawnSearchRadiusMeters
	);

	// A pick names its tile and the ones round it. The origin goes to the first spot there with a clear drop by fresh water:
	// the tile's own river, a lake beside it, then a neighbour's river. It stays at the pick where there is none, and goes to
	// the nearest shore where that is under water, as all of a wetland is. Once stopped it gives up, and
	// what it gives is no landing.
	worldgen::globe::Landing resolveLanding(
		const PlanetGround&					 ground,
		const worldgen::BiomeProvisionTable& provisions,
		const geometry::globe::Place&		 pick,
		const std::stop_token&				 stopToken = {}
	);

	// The best places to start, best first, all recommended() and apart from each other. The same planet gives the same ones.
	std::vector<worldgen::globe::Landing> findSuggestedLandings(
		const PlanetGround&					 ground,
		const worldgen::BiomeProvisionTable& provisions,
		const worldgen::SuggestedSiteQuery&	 query
	);

} // namespace world
