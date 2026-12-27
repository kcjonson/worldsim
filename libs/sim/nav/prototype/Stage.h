#pragma once

#include "Play.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

// Acts a play out: each tick it moves the world on, and each colonist by a tick of his own script unless the next step would
// take him past what he can see of his ground, as NavFeed::shareOfStep has it. Then he stands, and goes on from there once
// his ground is in.

namespace prototype {

	class Stage {
	  public:
		// With `isNobodyStopped` everyone walks as if his ground were always in.
		Stage(const Play& play, bool isNobodyStopped);

		// Moves on by one tick and adds what it asks to `requests`, which may hold earlier ticks of the same step. After the
		// play's last tick everyone stands and nothing is asked.
		void advance(Tick tick, Requests& requests);

		void landed(std::uint32_t ground);

		// Asks for every chunk still active to go.
		void letGoOfChunks(Requests& requests);

		struct Stop {
			std::size_t walker = 0;
			Tick		from = 0;
			Tick		until = 0; // the first tick he moved again, or the end
		};
		const std::vector<Stop>& stops() const { return stopped; }

	  private:
		struct Walker {
			std::size_t								next = 0;		// of his script's ticks
			std::size_t								nextEvent = 0;
			std::optional<geometry::globe::Place>	servedCentre;
			std::uint32_t							servedNumber = 0;
			std::optional<std::size_t>				stop; // the one he is in
		};

		bool mayGoOn(const Walker& walker, const WalkerScript& script) const;
		void take(std::int32_t chunk, std::map<std::int32_t, int>& holders, std::vector<std::int32_t>& in, std::vector<std::int32_t>& out);
		void leave(std::int32_t chunk, std::map<std::int32_t, int>& holders, std::vector<std::int32_t>& in, std::vector<std::int32_t>& out);

		const Play&					play;
		geometry::globe::Planet		planet;
		bool						isNobodyStopped;
		std::vector<Walker>			walkers;
		std::map<std::int32_t, int> held;			 // by anyone
		std::map<std::int32_t, int> heldByColonists;
		std::vector<Stop>			stopped;
	};

} // namespace prototype
