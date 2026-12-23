#pragma once

// The tools colonists hold and could spare: which of them a fellow colonist may take, and taking one off its holder. The
// decision's look for a tool, the walk to a holder, and the take as it lands all ask toolsToSpare, so what was offered is
// what may be taken. See /docs/technical/queries-and-chains.md (A cut whose tool he goes for).

#include "../EntityID.h"

#include <queries/QueryEvaluator.h>

#include <cstdint>
#include <string>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;
	struct Inventory;
	struct Task;

	/// Whether the work of `task` cuts with a tool of `toolType`.
	[[nodiscard]] bool cutsWith(const Task& task, const assets::AssetRegistry& registry, const std::string& toolType);

	/// The harvestable `task` cuts with a tool, or would go back to cut more of (ChainGoal::cutsAgain), or was cutting as it
	/// ended (Task::cutLast); 0 for none.
	[[nodiscard]] uint32_t toolCutOf(const Task& task, const assets::AssetRegistry& registry);

	/// How many of `tool` a fellow colonist may take from `holder` now. None from one who is asleep. One stays with a
	/// colonist whose task cuts with a tool of its type, from his setting out until the goods it cut are in, or brings in
	/// goods he would go back to cut more of with it (ChainGoal::cutsAgain); whatever a task of his carries for a goal stays
	/// too. A task that ended keeps the tool with him until he has decided what comes next (Task::cutLast). A two-hand tool is never spared. A rule about whose tool it is goes here.
	[[nodiscard]] uint32_t toolsToSpare(const World& world, const assets::AssetRegistry& registry, EntityID holder, uint32_t tool);

	/// List every tool a member of the colony could spare into `tools`, one row for each kind he holds.
	void listSpareTools(World& world, const assets::AssetRegistry& registry, std::vector<queries::HeldTool>& tools);

	/// Take one `defName` out of `holder`'s pack, else off his belt, else from a hand. Whether there was one.
	bool takeToolFrom(Inventory& holder, const std::string& defName);

} // namespace ecs
