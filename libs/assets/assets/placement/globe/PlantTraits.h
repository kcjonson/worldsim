#pragma once

#include "assets/TreeTraits.h"

#include <world/globe/Groves.h>

#include <globe/Place.h>

#include <cedar/vector/Types.h>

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

	// Half as wide as the drawing is.
	float crownRadius(const cedar::TessellatedMesh& mesh);

	// Trees are drawn with Lua's sines and cosines, whose last bits are each platform's own, and their crowns decide which
	// stand. So a crown counts to the nearest step. The step is a power of two: a radius of a round number is in the middle of
	// one, far from where the last bits would take it to the next.
	inline constexpr float kCrownStepMeters = 0.03125F;
	float				   steppedCrown(float radius);

} // namespace assets::globe
