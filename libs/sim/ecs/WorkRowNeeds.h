#pragma once

// What the work of each row of the player's work table asks of whoever does it: the skill it is scored with, and the tool
// it takes, both read from the config and the loaded definitions.
//
// See /docs/design/game-systems/colonists/work-priorities.md (Hovering a cell).

#include "EntityID.h"

#include <assets/Entries.h>

#include <string>
#include <vector>

namespace ecs {

	class World;

	/// What the work under one row, and under the rows under it, asks for; each once, in order. An empty one stands for work
	/// that asks for none, so all of it takes an axe only where "Axe" is alone.
	struct WorkRowNeeds {
		std::vector<std::string> skills;
		std::vector<std::string> tools; // tool types
	};

	/// By row index. It reads every loaded definition, for what each kind of cut takes.
	[[nodiscard]] std::vector<WorkRowNeeds> workRowNeeds(const assets::EntryLibrary& library);

	[[nodiscard]] bool holdsTool(const World& world, EntityID colonist, const std::string& toolType);

	/// Whether he has a tool of `toolType`, or could get one. A tool is his who holds it, so another colonist's never counts,
	/// and colonists don't fetch tools: he has one or he hasn't.
	[[nodiscard]] bool couldHaveTool(const World& world, EntityID colonist, const std::string& toolType);

} // namespace ecs
