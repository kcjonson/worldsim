#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The cases of the recorded play: who moves where, and what else happens.

namespace prototype {

	enum class Kind : std::uint8_t {
		Spread,	  // colonists live 40 to 100 m apart, each walking and working round a home of his own
		Forest,	  // they walk into dense forest in ranks about 52 m apart, 20 m at a time with a rest after each
		Stress,	  // the same without a rest and in one line 7 m apart, which no real play does: every place lies under many circles
		Bridge,	  // NavigationSystem.bench.cpp's BM_WalkingMovers: 100 m apart, 60 m east, no routes
		Wave,	  // spread, and several chunks become active in one tick
		Build,	  // spread, and huts go up among them, wall by wall
		OldPaths, // spread, over ground crossed long ago
		Churn,	  // spread, while chunks far off come and go all the time
		Walls,	  // spread, and long walls move across one way that is asked for again and again (Walls.h)
	};

	struct Scenario {
		std::string					name;
		Kind						kind = Kind::Spread;
		std::string					country;
		int							colonists = 1;
		int							animals = 0;
		int							speed = 1; // 1x or 10x
		std::uint32_t				ticks = 2400;
		double						hopelessPercent = 3.0; // of animals' goals, in pens nothing fits into (Pens.h)
		double						oldPathKilometers = 0.0;
		int							waveChunks = 0;
		int							churnedChunks = 0; // how many come and go
		int							huts = 0;
		bool						isSmoke = false;
		// The second time a smoke case is checked under load, it has this part of the search, so that most of it runs over many
		// steps while the ground changes under it.
		int							slowSearchPart = 200;
		std::vector<std::uint64_t>	seeds{1, 2, 3};
	};

	// Every case, the smoke ones first.
	std::vector<Scenario> allScenarios();

} // namespace prototype
