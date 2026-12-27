#pragma once

#include <globe/Place.h>
#include <nav/globe/NavFeed.h>
#include <nav/globe/StructureOutlines.h>
#include <world/globe/ChunkName.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

// Real ground, as the nav mesh is given it, kept in a file so that nothing else needs the planet (docs/technical/
// low-resolution-mesh.md, "The prototype"). MakeCountry.cpp writes it.

namespace prototype {

	struct CountryChunk {
		world::globe::ChunkName name;
		geometry::globe::Place	middle{0, 0, 0};
		bool					hasObstacles = false; // whether what stands on it was recorded

		// The corners of the chunk that sparse ground needs, counter-clockwise from above: where three chunks meet, and each
		// border point where water goes on over the border. Neighbours have the same ones along what they share.
		std::vector<geometry::globe::Place>		 border;
		std::size_t								 borderPoints = 0; // of the whole border
		std::vector<geometry::globe::NavOutline> water;			   // nav::globe::appendChunkWater's
		std::vector<nav::globe::Obstacle>		 obstacles;		   // sorted by key
	};

	// A hut on real ground, put up wall by wall.
	struct Building {
		geometry::globe::Place					   middle{0, 0, 0};
		std::vector<nav::globe::ObstacleKey>	   cleared; // felled before the first wall
		std::vector<nav::globe::StructureOutlines> stages;	// all of it as it is after each wall, and last with its door
	};

	struct Country {
		std::string				  name;
		geometry::globe::Planet	  planet{6'371'000'000};
		geometry::globe::Place	  centre{0, 0, 0};
		double					  obstacleReachMeters = 0.0;
		double					  walkMeters = 0.0; // round the centre: all the ground a walker there needs was recorded
		std::vector<CountryChunk> chunks; // the nearest to the centre first
		std::vector<Building>	  buildings;
		std::vector<geometry::globe::Place> pens;	  // Pens.h, not recorded
		std::vector<geometry::globe::Place> crossing; // Walls.h, not recorded: where its way begins and where it ends

		std::size_t obstacleCount() const;
	};

	void	saveCountry(const Country& country, const std::filesystem::path& path);
	Country loadCountry(const std::filesystem::path& path); // throws std::runtime_error

} // namespace prototype
