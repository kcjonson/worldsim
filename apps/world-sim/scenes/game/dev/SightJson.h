#pragma once

// The JSON of the sight views (sight-softening.md 8). `/api/state?what=sightBodies` lists each
// colonist's sight bodies as vision handed them out at its last pass, with kind, diameter in
// millimetres, centre in metres from the landing, and a placed body's def name, so a scenario can find a BigRock, and
// his build's path and the 64 side ranges of its forest shape in millimetres.
// `/api/state?what=sightTunables` and `/api/dev/sight` give the sight tunables with each one's range,
// for the Dev Tools tab's sliders. Measures print to three decimals.

#include <world/rendering/VisibilityCoverRenderer.h>

#include <vision/SightBody.h>
#include <vision/SightTunables.h>

#include <visibility/ForestDepth.h>
#include <world/coordinates/Frame.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace world_sim {

	/// One colonist's bodies, as VisionSystem::sightBodies gives them, with his build's path ("open",
	/// "leg", or "polygon") and the 64 ranges of its forest shape, as VisionSystem::sightShape gives them.
	struct ColonistSightBodies {
		std::uint64_t						   id = 0;
		std::string							   name;
		const world::Frame*					   eye	   = nullptr; // whose millimetres the bodies are in
		std::int64_t						   leadMm  = 0;
		std::int64_t						   reachMm = 0;
		std::string							   path;
		const geometry::SightSideValues*	   ranges = nullptr;
		// The greatest change of one side's range between his last two builds and over all he has made.
		std::int64_t						   rangeChangeMm		 = 0;
		std::int64_t						   greatestRangeChangeMm = 0;
		std::vector<vision::SightBody>		   bodies; // those `shadowEdges` index first
		const std::vector<vision::ShadowEdge>* shadowEdges = nullptr;
	};

	std::string sightBodiesJson(std::span<const ColonistSightBodies> colonists);

	/// `/api/state?what=cover`: what the cover drew last frame (sight-softening.md 10 and 12): its counts
	/// and CPU times, the seen feather's cells and pending cuts, and each colonist in view with his rim's
	/// move since the last frame, every soft body's triangle measures, and every shadow edge's band, each
	/// value also as it darkens the screen (the tint's alpha times it). `featherMm` is the feather tunable.
	std::string coverJson(const worldview::VisibilityCoverRenderer& cover, std::int64_t featherMm);

	/// Every tunable's value, its fixed bounds, and its start value.
	std::string sightTunablesJson(const vision::SightTunables& tunables);

	/// `tunables` with the field named `name` set to `value`, unclamped; false when no field has that name.
	bool setSightTunable(vision::SightTunables& tunables, const std::string& name, std::int64_t value);

} // namespace world_sim
