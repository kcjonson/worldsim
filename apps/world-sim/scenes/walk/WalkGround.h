#pragma once

#include "WalkPlanet.h"

#include <world/generation/GroveField.h>
#include <world/globe/ChunkGround.h>
#include <world/globe/ChunkLoader.h>
#include <world/rendering/globe/ChunkPicture.h>
#include <world/rendering/globe/GroundCamera.h>

#include <glm/vec2.hpp>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace world_sim::walk {

	// The ground a ChunkLoader keeps made round a view and whoever walks, and what the view's is drawn from. A chunk's shores
	// are drawn by its neighbours' too, so its picture waits for their ground.
	class WalkGround {
	  public:
		using ChunkName = world::globe::ChunkName;
		using Picture = std::shared_ptr<const worldview::globe::ChunkPicture>;

		WalkGround(WalkPlanet planet, const world::grove::CanopyCover& canopy);
		~WalkGround();
		WalkGround(const WalkGround&) = delete;
		WalkGround& operator=(const WalkGround&) = delete;

		const WalkPlanet&				 planet() const { return *ground; }
		world::globe::ChunkLoader&		 loader() { return chunks; }
		const world::globe::ChunkLoader& loader() const { return chunks; }

		// Holds what the camera shows and is about to, by how fast it goes over the ground, x east and y south.
		void look(const worldview::globe::GroundCamera& camera, const glm::dvec2& metersPerSecond);

		// Once a frame, after everyone has asked.
		void update();

		// The chunks the camera shows, the nearest to its middle first.
		std::vector<ChunkName> inView(const worldview::globe::GroundCamera& camera) const;

		std::vector<Picture> pictures(const std::vector<ChunkName>& names) const;

		// Those of the chunks in view, and then of the ones it is about to show.
		std::vector<Picture> pictures() const;

		// Those that can't be made, and why.
		std::map<ChunkName, std::string> failures() const;

	  private:
		struct Making {
			world::ChunkJob<Picture> job;
			Picture					 picture;
		};
		void askForPicture(ChunkName name);

		std::shared_ptr<const WalkPlanet> ground;
		world::grove::CanopyCover		  canopy;

		std::vector<geometry::globe::Place>				 corners; // of the view
		glm::dvec2										 speed{0.0};
		double											 pictureMeters = 0.0; // round the view, that pictures are made for
		std::optional<world::globe::ChunkLoader::HoldId> view;
		std::map<ChunkName, Making>						 made; // of those wanted
		std::vector<ChunkName>							 wanted;
		std::map<ChunkName, std::string>				 failed; // to be drawn

		world::globe::ChunkLoader chunks; // last, so that no job outlives what it reads
	};

} // namespace world_sim::walk
