#pragma once

// Colony membership, engine state the sim grants and removes: a human the colony spawns joins it, and a
// `<leave_colony/>` step leaves it. A member is a colonist: colony work is offered to him, his sight reveals the
// world to the player, and he appears in the colonist UI. A human who is not a member keeps his needs, mood,
// thoughts, and traits, and goes on meeting his needs.
//
// See /docs/technical/queries-and-chains.md (The human and the colony).

#include "EntityID.h"

#include <string_view>

namespace ecs {

	class World;

	/// The asset definition the colony's humans appear as.
	inline constexpr std::string_view kHumanDefinition = "Human";

	/// The kind conditions (near, count_near) and queries (`<from kind>`) look for that the engine answers when the
	/// conditions files map it to nothing: a recently seen kHumanDefinition mover who is a colony member.
	inline constexpr std::string_view kColonistKind = "colonist";

	/// The tag a member holds.
	struct ColonyMember {};

	/// He starts from the Everyone column of the work table (WorkPriorities.h), as those there are have it now.
	void joinColony(World& world, EntityID human);

	/// He decides at the AI's next update, where colony work is no longer offered to him.
	void leaveColony(World& world, EntityID human);

	[[nodiscard]] bool isColonyMember(const World& world, EntityID entity);

} // namespace ecs
