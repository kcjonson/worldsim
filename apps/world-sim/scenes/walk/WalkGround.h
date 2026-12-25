#pragma once

#include "WalkPlanet.h"

#include <world/generation/GroveShape.h>
#include <world/globe/GroundKeeper.h>
#include <world/rendering/globe/GroundPictures.h>

#include <map>
#include <memory>
#include <string>

namespace world_sim::walk {

	// A planet to walk on, its ground, and what the view of it is drawn from.
	class WalkGround {
	  public:
		WalkGround(WalkPlanet planet, const world::grove::CanopyCover& canopy);

		const WalkPlanet&						planet() const { return *ground; }
		world::globe::GroundKeeper&				keeper() { return kept; }
		const world::globe::GroundKeeper&		keeper() const { return kept; }
		worldview::globe::GroundPictures&		pictures() { return drawn; }
		const worldview::globe::GroundPictures& pictures() const { return drawn; }

		// Once a frame, after everyone has asked.
		void update();

		// The chunks that can't be made or drawn, and why.
		std::map<world::globe::ChunkName, std::string> failures() const;

	  private:
		std::shared_ptr<const WalkPlanet> ground;
		world::globe::GroundKeeper		  kept;
		worldview::globe::GroundPictures  drawn;
	};

} // namespace world_sim::walk
