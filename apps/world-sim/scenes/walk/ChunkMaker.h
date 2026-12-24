#pragma once

#include "WalkPlanet.h"

#include <world/generation/GroveField.h>
#include <world/globe/ChunkGround.h>
#include <world/rendering/globe/ChunkPicture.h>
#include <world/rendering/globe/GroundCamera.h>

#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace world_sim::walk {

	// Makes the chunks round a view on threads of its own, the nearest first, and forgets those far from it. A chunk's shores
	// are drawn by its neighbours' too, so it waits for their ground.
	class ChunkMaker {
	  public:
		ChunkMaker(WalkPlanet planet, const world::grove::CanopyCover& canopy);
		~ChunkMaker();
		ChunkMaker(const ChunkMaker&) = delete;
		ChunkMaker& operator=(const ChunkMaker&) = delete;

		const WalkPlanet& planet() const { return ground; }

		// The chunks any of which is in view, by how near the view's middle each comes.
		std::vector<world::globe::ChunkName> inView(const worldview::globe::GroundCamera& camera) const;

		// Those of the chunks in view that are made, and from now on the others are being.
		std::vector<std::shared_ptr<const worldview::globe::ChunkPicture>> pictures(const std::vector<world::globe::ChunkName>& wanted);

		// Those that couldn't be made, and why. They aren't tried again, and neither they nor their neighbours are drawn.
		std::map<world::globe::ChunkName, std::string> failures();

	  private:
		using ChunkName = world::globe::ChunkName;
		using Ground = std::shared_ptr<const world::globe::ChunkGround>;
		using Picture = std::shared_ptr<const worldview::globe::ChunkPicture>;

		struct Task {
			ChunkName			name;
			bool				isPicture = false;
			std::vector<Ground> grounds; // its own and its neighbours', for a picture
		};
		bool takeTask(Task& task); // with `guard` held
		void work(const std::stop_token& stop);

		WalkPlanet				  ground;
		world::grove::CanopyCover canopy;

		std::mutex									guard;
		std::condition_variable_any					wake;
		std::vector<ChunkName>						wanted;
		std::map<ChunkName, std::vector<ChunkName>> neighbours; // of those wanted
		std::map<ChunkName, Ground>					grounds;
		std::map<ChunkName, Picture>				made;
		std::map<ChunkName, std::string>			failed;
		std::set<ChunkName>							groundsInHand;
		std::set<ChunkName>							picturesInHand;

		std::vector<std::jthread> threads; // last, so that they end first
	};

} // namespace world_sim::walk
