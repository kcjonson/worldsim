#pragma once

#include "WalkPlanet.h"

#include <cedar/vector/Types.h>
#include <globe/Place.h>
#include <nav/globe/NavFeed.h>
#include <world/rendering/globe/GroundCamera.h>

#include <glm/vec2.hpp>

#include <vector>

namespace world_sim::walk {

	// Something solid put on the ground by hand: the rock at a pole, a stand-in tree, or the stand-in hut.
	struct Thing {
		enum class Kind { Pole, Tree, Hut };
		Kind				   kind = Kind::Tree;
		geometry::globe::Place place{0, 0, 0};
		nav::globe::Obstacle   obstacle;
		int					   look = 0; // of a tree
	};

	// How far a thing's outline reaches from its place.
	inline constexpr double kThingReachMeters = 3.0;

	// Where to look at things.
	struct Site {
		const char*			   name = "";
		geometry::globe::Place place{0, 0, 0};
	};

	struct WalkThings {
		std::vector<Thing> things;
		std::vector<Site>  sites; // the pole first
	};
	WalkThings layThings(const WalkPlanet& planet);

	// Whether all the ground within `meters` of a place is dry.
	bool isDry(const WalkPlanet& planet, const geometry::globe::Place& place, double meters);

	// Trees stand up the screen whichever way the ground is turned. The hut is square to north where it is, so it turns.
	void drawThing(const Thing& thing, const worldview::globe::GroundCamera& camera);

	// Pixels from the view's top left.
	glm::dvec2 onScreen(const worldview::globe::GroundCamera& camera, const geometry::globe::Place& place);

	// A mesh in metres from a spot on the ground, x right and y down the screen.
	void drawMesh(const cedar::TessellatedMesh& mesh, const glm::dvec2& at, double pixelsPerMeter);

} // namespace world_sim::walk
