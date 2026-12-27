#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The cases of the recorded play: who moves where, and what else happens.

namespace prototype {

	enum class Kind : std::uint8_t {
		Spread,	  // colonists live apart, each walking and working round a home of his own
		Forest,	  // they walk into dense forest side by side
		Wave,	  // spread, and several chunks become active in one tick
		Build,	  // spread, and huts go up among them, wall by wall
		OldPaths, // spread, over ground crossed long ago
		Churn,	  // spread, while chunks far off come and go all the time
	};

	struct Scenario {
		std::string	  name;
		Kind		  kind = Kind::Spread;
		std::string	  country;
		int			  colonists = 1;
		int			  animals = 0;
		int			  speed = 1; // 1x or 10x
		std::uint32_t ticks = 2400;
		double		  oldPathKilometers = 0.0;
		int			  waveChunks = 0;
		int			  churnedChunks = 0; // how many come and go
		int			  huts = 0;
		bool		  isSmoke = false;
	};

	// Every case, the smoke ones first.
	std::vector<Scenario> allScenarios();

} // namespace prototype
