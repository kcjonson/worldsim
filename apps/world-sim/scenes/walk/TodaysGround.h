#pragma once

#include "GroundSurvey.h"

#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkManager.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/generation/GroveField.h>
#include <world/rendering/ChunkRenderer.h>
#include <world/rendering/GroundTileBank.h>
#include <worldgen/data/Biome.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <memory>

namespace world_sim::walk {

	// Today's ground of the same kind, drawn by today's renderer, to look at and to time the new one beside.
	class TodaysGround {
	  public:
		struct Args {
			worldgen::Biome one = worldgen::Biome::TemperateGrassland;
			worldgen::Biome other = worldgen::Biome::TemperateGrassland; // meets it in the middle
			bool			hasRiver = false;							 // through `one` alone
		};
		TodaysGround(const worldview::GroundTileBank& tiles, const world::grove::CanopyCover& canopy, const Args& args);
		~TodaysGround();

		// Metres right and down the screen from where it starts, where the game draws south at the top.
		void lookAt(const glm::dvec2& onScreenMeters);
		void moveBy(const glm::dvec2& onScreenMeters) { lookAt(looksAt + onScreenMeters); }

		// The country round where it starts. All of it has to be made, which `prepare` sees to for a view that has it.
		GroundSurvey survey(const glm::dvec2& size) const;

		// False while chunks in view are still being made.
		bool prepare(const glm::ivec2& viewport, float zoom);
		void draw(const glm::ivec2& viewport, float zoom);

		std::size_t bytesInView() const;
		std::size_t chunksInView() const { return renderer->lastChunkCount(); }

	  private:
		world::WorldGrid::Scope					  sheet;
		std::unique_ptr<world::ChunkManager>	  chunks;
		std::unique_ptr<worldview::ChunkRenderer> renderer;
		world::WorldCamera						  camera;
		world::WorldPoint						  start;
		glm::dvec2								  looksAt{0.0};
	};

} // namespace world_sim::walk
