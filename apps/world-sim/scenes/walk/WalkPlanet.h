#pragma once

#include <globe/Place.h>
#include <globe/WaterOutline.h>
#include <world/globe/GroundChunks.h>
#include <world/rendering/globe/ShorePicture.h>
#include <worldgen/data/Biome.h>
#include <worldgen/globe/PlanetBiomes.h>

#include <memory>
#include <optional>
#include <vector>

namespace world_sim::walk {

	// A planet made up on the spot: every biome in tiles of about 30 km on an Earth, the sea more often than the rest, and
	// what rivers are laid on it by hand.
	struct WalkPlanet {
		std::shared_ptr<const world::globe::GroundChunks>	 chunks;
		std::shared_ptr<const worldgen::globe::PlanetBiomes> biomes;
		std::vector<geometry::globe::GroundPatch>			 water;
		std::vector<worldview::globe::RiverCourse>			 rivers;

		double						   radiusMeters() const { return chunks->mesh().rows().radiusMeters(); }
		const geometry::globe::Planet& planet() const { return chunks->mesh().planet(); }
	};

	WalkPlanet makeWalkPlanet(double radiusMeters);

	// A winding river of 1.4 km past a place. Its width swells and shrinks by a quarter.
	struct RiverArgs {
		geometry::globe::Place middle{0, 0, 0};
		double				   widthMeters = 8.0;
		double				   heading = 0.6; // radians south of east
	};
	void layRiver(WalkPlanet& planet, const RiverArgs& args);

	// The first place east along a circle of latitude where one biome gives way to another and there is as much of both. The
	// same biome twice asks for a place where there is nothing else for a kilometre.
	struct BorderArgs {
		double			latitudeDegrees = 0.0;
		double			longitudeDegrees = 0.0;
		worldgen::Biome one = worldgen::Biome::Ocean;
		worldgen::Biome other = worldgen::Biome::Ocean;
	};
	std::optional<geometry::globe::Place> findBorder(const WalkPlanet& planet, const BorderArgs& args);

} // namespace world_sim::walk
