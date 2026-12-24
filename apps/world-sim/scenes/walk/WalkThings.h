#pragma once

#include "WalkPlanet.h"

#include <cedar/vector/Types.h>
#include <globe/Place.h>
#include <nav/globe/NavFeed.h>
#include <nav/globe/StructureOutlines.h>
#include <world/rendering/globe/GroundCamera.h>

#include <glm/vec2.hpp>

#include <optional>
#include <vector>

namespace world_sim::walk {

	// Something solid put on the ground by hand: the rock at a pole, or a stand-in tree.
	struct Thing {
		enum class Kind { Pole, Tree };
		Kind				   kind = Kind::Tree;
		geometry::globe::Place place{0, 0, 0};
		nav::globe::Obstacle   obstacle;
		int					   look = 0; // of a tree
	};

	// How far a thing's outline reaches from its place.
	inline constexpr double kThingReachMeters = 3.0;

	// A stand-in house of one room, walled to the edges of its foundation, with a door in the middle of its south side. It is
	// square to north where it stands. Until the door is open the wall is whole.
	struct House {
		geometry::globe::Place place{0, 0, 0};
		bool				   isOpen = false;

		nav::globe::StructureOutlines outlines(const geometry::globe::Planet& planet) const;
	};
	void drawHouse(const House& house, const geometry::globe::Planet& planet, const worldview::globe::GroundCamera& camera);

	// Where to look at things.
	struct Site {
		const char*			   name = "";
		geometry::globe::Place place{0, 0, 0};
	};

	struct WalkThings {
		std::vector<Thing>	 things;
		std::optional<House> house;
		std::vector<Site>	 sites; // the pole first
	};
	WalkThings layThings(const WalkPlanet& planet);

	// Whether all the ground within `meters` of a place is dry.
	bool isDry(const WalkPlanet& planet, const geometry::globe::Place& place, double meters);

	// Trees stand up the screen whichever way the ground is turned.
	void drawThing(const Thing& thing, const worldview::globe::GroundCamera& camera);

	// Pixels from the view's top left.
	glm::dvec2 onScreen(const worldview::globe::GroundCamera& camera, const geometry::globe::Place& place);

	// A mesh in metres from a spot on the ground, x right and y down the screen.
	void drawMesh(const cedar::TessellatedMesh& mesh, const glm::dvec2& at, double pixelsPerMeter);

} // namespace world_sim::walk
