#pragma once

// Every random draw of the simulation comes from the session's seed, the entity it is for, the number of the update it is
// made in, and its purpose, never from a stream entities share: what one entity draws changes nobody else's draws.
// World::drawsFor makes the generator. docs/technical/simulation-threading.md, The same game on every machine.

#include "EntityID.h"

#include <random/Pcg32.h>
#include <random/SplitMix64.h>

#include <cstdint>

namespace ecs {

	/// What a generator's draws are for. Two generators made for one entity in one update differ by this or by their index;
	/// draws made one after another from one generator differ by themselves.
	enum class DrawPurpose : uint8_t {
		/// His decision in the update: the points and weighted picks of its queries, and of the steps the chain it starts runs.
		Decision,
		/// The same, for the decision made again where a need's walk ends.
		ArrivalDecision,
		/// The chain he runs, advanced once an update: the targets its steps find and what a harvest gives.
		Chain,
		/// The hourly episode roll: the first look's moment, the roll, each behavior's target, and the pick.
		EpisodeRoll,
		/// The target of an episode asked for by a dev tool, by how many episodes began for him at the same moment.
		AskedEpisode,
		/// The line a thought takes, by the revision of his thoughts it is added to.
		ThoughtLine,
		/// Whether an idle thought comes, by the idle source.
		IdleThought,
	};

	/// Each step mixes the seed whole, so neighboring entities, consecutive updates, and small indexes share nothing.
	[[nodiscard]] constexpr foundation::Pcg32
	entityDraws(uint64_t sessionSeed, EntityID entity, uint64_t update, DrawPurpose purpose, uint64_t index = 0) {
		uint64_t seed = foundation::deriveSeed(sessionSeed, entity);
		seed = foundation::deriveSeed(seed, update);
		seed = foundation::deriveSeed(seed, static_cast<uint64_t>(purpose));
		return foundation::Pcg32(foundation::deriveSeed(seed, index));
	}

} // namespace ecs
