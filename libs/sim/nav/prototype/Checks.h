#pragma once

#include "MeshVariant.h"

#include <cstdint>
#include <string>
#include <vector>

// What has to be true of every variant, however fast it is. None of it is timed.

namespace prototype {

	struct CheckResult {
		std::string name;
		bool		isPassed = false;
		std::string detail;
	};

	// Every route of a play answered with all that was asked for in the mesh, tick by tick: what a mesh nobody waits for would
	// say. By the request's id.
	std::vector<RouteReply> settledAnswers(const VariantEntry& entry, const CountryMap& map, const Play& play);

	// 1. While chunks are active, and again when all have gone, the mesh is what one made fresh of the same things is.
	// 2. When all have gone, it is what a mesh of the detailed ground alone is, put together here from the recorded country.
	// 3. Every colonist's answer is what it is with no sparse ground.
	std::vector<CheckResult> checkVariant(const VariantEntry& entry, const CountryMap& map, const Play& play);

	// That AskQueue gives the edits the game's own NavFeed gives, tick by tick, for the same movers.
	CheckResult compareWithNavFeed(const CountryMap& map, const Play& play);

	// The least that shows what Fence.h's stand-in costs in truth: two round grounds with sparse ground about them, and a way
	// from one to the other, which bends at the waist between them.
	std::vector<CheckResult> checkFence(std::uint64_t seed);

} // namespace prototype
