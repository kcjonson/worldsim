#pragma once

#include <globe/Place.h>
#include <globe/WaterOutline.h>
#include <world/globe/GroundChunks.h>
#include <world/rendering/globe/ShorePicture.h>
#include <worldgen/data/Biome.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/data/PlanetParams.h>
#include <worldgen/globe/PlanetBiomes.h>

#include <memory>
#include <optional>
#include <vector>

namespace world_sim::walk {

	// A planet to look at, and what rivers are laid on it by hand.
	struct WalkPlanet {
		std::shared_ptr<const world::globe::GroundChunks>	 chunks;
		std::shared_ptr<const worldgen::globe::PlanetBiomes> biomes;
		std::vector<geometry::globe::GroundPatch>			 water;
		std::vector<worldview::globe::RiverCourse>			 rivers;

		double						   radiusMeters() const { return chunks->mesh().rows().radiusMeters(); }
		const geometry::globe::Planet& planet() const { return chunks->mesh().planet(); }
	};

	// One the game's world generator made.
	WalkPlanet walkPlanetOf(std::shared_ptr<const worldgen::GeneratedWorld> world);

	// What to have it make: few tiles, and a warm north pole on dry land at 0.1 and 1 of Earth's radius. Other radii get
	// what they get.
	worldgen::PlanetParams walkPlanetParams(double earthRadii);

	// One made up on the spot, to time the drawing on: every biome in tiles of about 30 km on an Earth, the sea more often than
	// the rest.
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
