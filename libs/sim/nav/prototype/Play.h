#pragma once

#include "CountryMap.h"
#include "Scenario.h"

#include <globe/PatchableMesh.h>
#include <globe/Place.h>

#include <cstdint>
#include <limits>
#include <vector>

// A recorded play: what is asked of the mesh at each 50 ms tick. It is worked out beforehand from the country, the scenario,
// and a seed, and nothing in it depends on what a mesh answers, so every variant is asked exactly the same.

namespace prototype {

	using Tick = std::uint32_t;
	inline constexpr Tick	kNever = std::numeric_limits<Tick>::max();
	inline constexpr double kTickSeconds = 0.05;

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
		Tick						askedAt = 0;
		Tick						neededBy = kNever; // from this tick on he has to stand if it isn't in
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
		std::uint32_t					  id = 0;
		Traveller						  who = Traveller::Colonist;
		geometry::globe::Place			  start{0, 0, 0};
		std::vector<geometry::globe::Place> goals;
		Tick							  askedAt = 0;
	};

	// Everything asked in one tick. The numbers are places in the play's lists, and chunks' in the country's.
	inline constexpr double kFramesPerSecond = 60.0;

	struct TickRequests {
		std::vector<geometry::globe::Place> movers; // where each colonist is
		std::vector<std::uint32_t>			grounds;
		std::vector<std::uint32_t>			structures;
		std::vector<std::int32_t>			chunksIn;
		std::vector<std::int32_t>			chunksOut;
		std::vector<std::uint32_t>			routes;

		// What the player's side asks once the tick is over, one a frame: is this place open ground? In order of time.
		struct Query {
			geometry::globe::Place place{0, 0, 0};
			double				   at = 0.0; // a share of the tick's own length
		};
		std::vector<Query> queries;
	};

	struct Play {
		Scenario	  scenario;
		std::uint64_t seed = 0;

		std::vector<GroundAsk>	  grounds; // by id
		std::vector<StructureAsk> structures;
		std::vector<RouteRequest> routes;

		// What is there before the first tick, untimed.
		std::vector<std::uint32_t> groundsBefore;
		std::vector<std::int32_t>  chunksBefore;

		std::vector<TickRequests> ticks;

		// Those still active after the last tick. Letting go of them is the last thing asked, for the check that nothing of them
		// is left.
		std::vector<std::int32_t> chunksLeft;
	};

	Play makePlay(CountryMap& map, const Scenario& scenario, std::uint64_t seed);

	// Changes with anything asked, and with the country itself.
	std::uint64_t fingerprintOf(const CountryMap& map, const Play& play);

} // namespace prototype
