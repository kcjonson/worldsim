#pragma once

#include "assets/TreeTraits.h"

#include <world/globe/Groves.h>

#include <globe/Place.h>

#include <cstdint>
#include <optional>

namespace assets::globe {

	// A plant's age class and variant, from where it stands: computeTreeTraits on the globe. Its own draws are those of a cell
	// of about 10 cm, on the grid that places are on. The groves are smooth, and read at the place itself.
	struct PlantTraitsArgs {
		const AssetDefinition&		  def;
		const world::globe::Groves&	  groves;
		const geometry::globe::Place& place;
		std::uint64_t				  worldSeed = 0;
		std::optional<float>		  stand{}; // Groves::standAt there, where it is known
	};
	TreeTraits plantTraits(const PlantTraitsArgs& args);

} // namespace assets::globe
