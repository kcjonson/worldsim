#pragma once

#include <assets/placement/AsyncChunkProcessor.h>
#include <world/camera/WorldCamera.h>
#include <world/generation/GroveShape.h>
#include <world/globe/GroundKeeper.h>
#include <world/planet/PlanetGround.h>
#include <world/rendering/globe/GlobeGroundRenderer.h>
#include <world/rendering/globe/GroundPictures.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace world_sim {

	// The planet's ground as the game plays on it: kept for whoever holds it, and drawn where the camera looks.
	class WorldGround {
	  public:
		// The planet's grid has to be installed first, and to outlast this. The tiles have to as well.
		WorldGround(
			std::shared_ptr<const worldgen::GeneratedWorld> world, const world::grove::CanopyCover& canopy, const worldview::GroundTileBank& tiles
		);

		struct View {
			const world::WorldCamera& camera;
			glm::ivec2				  viewport{0}; // logical pixels
			float					  pixelsPerMeter = world::kBasePixelsPerMeter;
			glm::dvec2				  metersPerSecond{0.0}; // of the camera, east and south
		};
		// Once a frame, after everyone has asked for theirs.
		void update(const View& view);
		void draw(const View& view, float framebufferScale);

		world::globe::GroundKeeper&		  keeper() { return kept; }
		const world::globe::GroundKeeper& keeper() const { return kept; }
		std::uint64_t					  worldSeed() const { return seed; }

		// The chunks the camera showed at the last update, the nearest to its middle first, and those of them that the last draw
		// had a picture of.
		const std::vector<world::ChunkCoordinate>& inView() const { return seen; }
		const std::vector<world::ChunkCoordinate>& drawn() const { return shown; }
		// How many of those in view have their picture.
		std::size_t picturesInView() const { return pictures.of(seen).size(); }
		// What a chunk's picture takes on the graphics card.
		std::size_t cardBytes(world::ChunkCoordinate chunk) const;

		assets::AsyncChunkProcessor::Args placingWith(assets::PlacementExecutor& placement);

		// The chunks that can't be made or drawn, and why.
		std::map<world::ChunkCoordinate, std::string> failures() const;

	  private:
		std::shared_ptr<const world::PlanetGround> planet;
		std::uint64_t							   seed = 0;
		world::globe::GroundKeeper				   kept;
		worldview::globe::GroundPictures		   pictures;
		worldview::globe::GlobeGroundRenderer	   renderer;
		std::vector<world::ChunkCoordinate>		   seen;
		std::vector<world::ChunkCoordinate>		   shown;
		std::chrono::steady_clock::time_point	   startedAt = std::chrono::steady_clock::now(); // of the water's clock
	};

} // namespace world_sim
