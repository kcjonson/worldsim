#pragma once

#include "CountryMap.h"
#include "Scenario.h"

#include <globe/PatchableMesh.h>
#include <globe/Place.h>

#include <cstdint>
#include <limits>
#include <vector>

// A recorded play: what is asked of the mesh at each 50 ms tick. It is worked out beforehand from the country, the scenario,
// and a seed, so every variant is asked the same. Only when a colonist asks depends on the variant: he has a script on a clock
// of his own, which stands still while he waits for ground (Stage.h).

namespace prototype {

	using Tick = std::uint32_t;
	inline constexpr std::uint32_t kNever = std::numeric_limits<std::uint32_t>::max();
	inline constexpr double kTickSeconds = 0.05;
	inline constexpr double kFramesPerSecond = 60.0;

	// NavFeed's and the colonists' sizes.
	inline constexpr double		  kSightMeters = 30.0;
	inline constexpr double		  kGroundMeters = 46.0;
	inline constexpr double		  kRetakeMeters = 4.0;
	inline constexpr double		  kWalkMetersPerSecond = 2.0;
	inline constexpr double		  kChunkTakeMeters = 128.0;
	inline constexpr double		  kChunkKeepMeters = 256.0;
	inline constexpr std::int64_t kMoverRadiusMillimeters = 300;

	// Detailed ground for a colonist: the disc round where he stood, with the water of its chunks and all that is solid on it.
	struct GroundAsk {
		std::uint32_t				id = 0;
		std::int32_t				mover = -1; // -1 for ground from long ago
		std::uint32_t				number = 0; // of all this mover's, from 1
		geometry::globe::Place		centre{0, 0, 0};
		geometry::globe::NavOutline outline;
		std::vector<std::int32_t>	chunks; // all it needs, by their index in the country
		Tick						askedAt = 0; // by his own clock
	};

	// A hut as it is from now on. It is in time if it is in by the next tick, as walls are today.
	struct StructureAsk {
		std::uint32_t id = 0;
		std::int32_t  building = 0;
		std::int32_t  stage = 0; // of Building::stages. What it stands on is felled with the first.
		Tick		  askedAt = 0;
	};

	enum class Traveller : std::uint8_t { Colonist, Animal };

	struct RouteRequest {
		std::uint32_t						id = 0;
		Traveller							who = Traveller::Colonist;
		geometry::globe::Place				start{0, 0, 0};
		std::vector<geometry::globe::Place> goals;
		Tick								askedAt = 0; // by a colonist's own clock, or the world's for an animal
		// To a pen (Pens.h), and searched for from the start only (PathArgs::goalSidePhase 0). The game's search goes from the
		// goal first, and finds a pocket of under 2,000 expansions shut at once. This costs what a larger one would.
		bool isHopeless = false;
	};

	struct WalkerEvent {
		enum class What : std::uint8_t { Ground, Route, ChunkTaken, ChunkLeft };

		Tick		  at = 0; // by his own clock
		What		  what = What::Ground;
		std::uint32_t id = 0; // of the ask, or the chunk's index in the country
	};

	struct WalkerScript {
		std::vector<geometry::globe::Place> places; // by his own ticks
		std::vector<WalkerEvent>			events; // in order of time
	};

	// What the player's side asks between steps, one a frame: is this place open ground?
	struct Query {
		geometry::globe::Place place{0, 0, 0};
		double				   at = 0.0; // in ticks from the beginning
	};

	// What happens whatever the colonists do.
	struct WorldTick {
		std::vector<std::uint32_t> structures;
		std::vector<std::uint32_t> routes; // animals', and in Kind::Walls anyone's over the walls' way
		std::vector<std::int32_t>  chunksTaken;
		std::vector<std::int32_t>  chunksLeft;
	};

	// Everything asked in one step. The numbers are places in the play's lists, and chunks' in the country's.
	struct Requests {
		std::vector<geometry::globe::Place> movers; // where each colonist is
		std::vector<std::uint32_t>			grounds;
		std::vector<std::uint32_t>			structures;
		std::vector<std::int32_t>			chunksIn;
		std::vector<std::int32_t>			chunksOut;
		std::vector<std::uint32_t>			routes;

		// Of those, what colonists began and ceased to hold, for ground that is asked for and then walked away from.
		std::vector<std::int32_t> chunksReached;
		std::vector<std::int32_t> chunksForsaken;
	};

	struct Play {
		Scenario				scenario;
		std::uint64_t			seed = 0;
		geometry::globe::Planet planet{6'371'000'000};

		std::vector<GroundAsk>	  grounds; // by id
		std::vector<StructureAsk> structures;
		std::vector<RouteRequest> routes;

		// What is there before the first tick, untimed.
		std::vector<std::uint32_t> groundsBefore;
		std::vector<std::int32_t>  chunksBefore; // held by colonists, one entry for each who does

		std::vector<WalkerScript> walkers;
		std::vector<WorldTick>	  world;
		std::vector<Query>		  queries; // in order of time

		std::int64_t			   hopelessAsks = 0; // animals' whose goal is in a pen (Pens.h)
		std::vector<std::uint32_t> crossings;		 // the routes over the walls' way (Walls.h)
	};

	Play makePlay(CountryMap& map, const Scenario& scenario, std::uint64_t seed);

	// Changes with anything asked, and with the country itself.
	std::uint64_t fingerprintOf(const CountryMap& map, const Play& play);

} // namespace prototype
