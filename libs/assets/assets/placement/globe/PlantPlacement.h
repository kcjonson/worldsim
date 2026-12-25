#pragma once

#include "GroundAround.h"
#include "PlantRules.h"

#include "assets/TreeTraits.h"

#include <world/globe/Groves.h>
#include <world/globe/PlantCells.h>

#include <globe/Frame.h>
#include <globe/Place.h>
#include <worldgen/globe/GroundArea.h>
#include <worldgen/globe/PlanetWater.h>

#include <glm/ext/vector_int2_sized.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

// Which plants and rocks a chunk of the round planet starts with (docs/technical/world-coordinates.md sections 5.1 and 8), by
// the same asset definitions as PlacementExecutor.
//
// Every spot where one may start (world::globe::PlantCells) has its own draws, and the spots of a kind have an order that is
// drawn too. A spot holds its plant unless one that stands before it, of an earlier kind or of its own and earlier in the
// order, is too near or leaves it too little chance. So whether a plant stands is a question about its place alone, and a
// chunk answers it for the spots past its border that have a say in its own as their chunks do, as far out as that goes.

namespace assets::globe {

	struct PlacedPlant {
		geometry::globe::Place place;
		glm::i32vec2		   micrometers{0}; // from the chunk's middle, in its frame. Gives back the place
		std::uint32_t		   kind = 0;	   // in PlantPlacement::kinds()
		std::uint64_t		   key = 0;		   // its own on the whole planet: for its removal, and whatever else is drawn for it
		float				   rotation = 0.0F;
		float				   scale = 1.0F;
		glm::vec4			   colorTint{1.0F};
		float				   anchorRise = 0.0F; // as PlacedEntity has it, and the next three
		bool				   isTallOccluder = false;
		std::uint32_t		   templateId = 0;
		TreeTraits			   traits;

		bool operator==(const PlacedPlant&) const = default;
	};

	inline geometry::globe::Place placeOf(const geometry::globe::Frame& chunkFrame, const glm::i32vec2& micrometers) {
		return chunkFrame.toPlace(glm::dvec2(micrometers) * 1e-6);
	}

	class PlantPlacement {
	  public:
		struct Args {
			const AssetRegistry&			  registry;
			std::span<const std::string>	  spawnOrder; // PlacementExecutor::getSpawnOrder()
			const world::globe::GroundChunks& chunks;
			std::uint64_t					  worldSeed = 0;
		};
		// The registry and the chunks have to outlast it, and the registry's definitions to stay as they are.
		explicit PlantPlacement(const Args& args);

		struct ChunkArgs {
			const worldgen::globe::PlanetBiomes& planet;

			// All rivers and ponds with any ground in an area, as PlanetWater::around gives them. It is asked for as far out as
			// the plants here read, which is past what the chunk's ground was made with, and once more where that was too little.
			std::function<worldgen::globe::WaterNear(const worldgen::globe::GroundArea&)> waterIn;

			const world::globe::ChunkGround&   ground;
			const world::globe::GroundAnswers& answers;
			const world::SurfaceFieldParams&   field;
		};
		// Kind by kind, and last what stands at a pole. For any thread.
		std::vector<PlacedPlant> place(const ChunkArgs& args) const;

		const std::vector<std::string>& kinds() const { return names; }

	  private:
		class Chunk;

		// What stands at a pole (PlacementParams::pole): there for good, whatever the ground, with nothing else on it.
		struct PoleThing {
			PlacedPlant			   placed;
			world::globe::ChunkName chunk;
			double				   reachMeters = 0.0; // of its drawing, from the pole
		};
		void addPole(const AssetRegistry& registry, Pole pole);

		const world::globe::GroundChunks&	  chunks;
		std::uint64_t						  worldSeed;
		std::vector<std::string>			  names;
		std::vector<PlantRule>				  rules;
		std::vector<world::globe::PlantCells> cells; // by kind
		world::globe::Groves				  groves;
		std::vector<PoleThing>				  poles;
	};

} // namespace assets::globe
