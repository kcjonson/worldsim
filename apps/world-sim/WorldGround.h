#pragma once

#include <assets/placement/AsyncChunkProcessor.h>
#include <globe/Place.h>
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
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	// The planet's ground as the game plays on it: kept for whoever holds it, and drawn where the camera looks.
	class WorldGround {
	  public:
		struct Landing {
			geometry::globe::Place drop;
			double				   meters = 0.0; // round it
		};

		// The planet's grid has to be installed first, and to outlast this. The tiles have to as well. The landing's ground is
		// held from now on, as the simulation's.
		WorldGround(
			std::shared_ptr<const worldgen::GeneratedWorld> world,
			const world::grove::CanopyCover&				canopy,
			const worldview::GroundTileBank&				tiles,
			const Landing&									landing
		);
		// Once the crew hold ground of their own. Nothing after the first time.
		void letGoOfLanding();

		struct View {
			const world::WorldCamera& camera;
			glm::ivec2				  viewport{0}; // logical pixels
			float					  pixelsPerMeter = world::kBasePixelsPerMeter;
			glm::dvec2				  metersPerSecond{0.0}; // of the camera, east and south
			worldview::globe::CanShow canShow = {};
			std::vector<geometry::globe::Place> mayJumpTo = {}; // the camera, at any moment
		};
		// Once a frame, after everyone has asked for theirs.
		void update(const View& view);
		void draw(const View& view, float framebufferScale);

		world::globe::GroundKeeper&		  keeper() { return kept; }
		const world::globe::GroundKeeper& keeper() const { return kept; }
		std::uint64_t					  worldSeed() const { return seed; }

		// The chunks the camera showed at the last update that can show, the nearest to its middle first, and those of them that the last draw
		// had a picture of.
		const std::vector<world::ChunkCoordinate>& inView() const { return seen; }
		const std::vector<world::ChunkCoordinate>& drawn() const { return shown; }
		// How many of those in view have their picture.
		std::size_t picturesInView() const { return pictures.of(seen).size(); }
		// What the game waits for before it starts: each chunk in view placed and with its picture, and the landing's placed.
		struct Readiness {
			std::size_t ready = 0;
			std::size_t wanted = 0;

			bool isAll() const { return ready == wanted; }
		};
		Readiness readiness() const;
		// What a chunk's picture takes on the graphics card.
		std::size_t cardBytes(world::ChunkCoordinate chunk) const;

		assets::AsyncChunkProcessor::Args placingWith(assets::PlacementExecutor& placement);

		// The chunks that can't be made or drawn, and why.
		std::map<world::ChunkCoordinate, std::string> failures() const;

	  private:
		std::shared_ptr<const world::PlanetGround> planet;
		std::uint64_t							   seed = 0;
		world::globe::GroundKeeper				   kept;
		std::optional<world::globe::GroundKeeper::HoldId> landingHold;
		std::vector<world::ChunkCoordinate>		   landingChunks;
		worldview::globe::GroundPictures		   pictures;
		worldview::globe::GlobeGroundRenderer	   renderer;
		std::vector<world::ChunkCoordinate>		   seen;
		std::vector<world::ChunkCoordinate>		   shown;
		std::chrono::steady_clock::time_point	   startedAt = std::chrono::steady_clock::now(); // of the water's clock
	};

} // namespace world_sim
