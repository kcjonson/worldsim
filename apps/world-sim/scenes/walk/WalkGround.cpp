#include "WalkGround.h"

#include <world/chunk/SurfaceFieldParams.h>
#include <world/globe/ChunkGround.h>

#include <span>
#include <utility>

namespace world_sim::walk {

	WalkGround::WalkGround(WalkPlanet planet, const world::grove::CanopyCover& canopy)
		: ground(std::make_shared<const WalkPlanet>(std::move(planet))),
		  kept(
			  {.chunks = ground->chunks,
			   .make =
				   [planet = ground](world::globe::ChunkName name) {
					   return world::globe::makeChunkGround(
						   {.chunks = *planet->chunks, .planet = *planet->biomes, .water = planet->water, .name = name}
					   );
				   },
			   .field = world::defaultSurfaceFieldParams(ground->biomes->world().params.seed)}
		  ),
		  drawn(
			  {.keeper = kept,
			   .make =
				   [planet = ground,
					canopy](const world::globe::ChunkGround& chunk, std::span<const world::globe::ChunkGround* const> neighbours) {
					   return worldview::globe::makeChunkPicture(
						   {.chunks = *planet->chunks,
							.planet = *planet->biomes,
							.ground = chunk,
							.neighbours = neighbours,
							.rivers = planet->rivers,
							.canopy = canopy}
					   );
				   }}
		  ) {}

	void WalkGround::update() {
		kept.update();
		drawn.update();
	}

	std::map<world::globe::ChunkName, std::string> WalkGround::failures() const {
		std::map<world::globe::ChunkName, std::string> out = kept.failures();
		out.insert(drawn.failures().begin(), drawn.failures().end());
		return out;
	}

} // namespace world_sim::walk
