#include "WorkStallText.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>

#include <algorithm>

namespace world_sim::adapters {

	std::string stallText(const ecs::WorkStallReason& reason, bool someoneIdle) {
		switch (reason.stall) {
			case ecs::WorkStall::NobodyAllowed: return "Nobody allowed";
			case ecs::WorkStall::Missing: return "Missing " + missingNames(reason.missing);
			case ecs::WorkStall::NotReady: return "Not ready yet";
			case ecs::WorkStall::NoRoom: return "No room";
			case ecs::WorkStall::Unseen: return "Nobody allowed has seen it";
			case ecs::WorkStall::Unreachable: return "Nobody can reach it";
			case ecs::WorkStall::EveryoneBusy: return someoneIdle ? "Those who could are busy" : "Everyone's busy";
			case ecs::WorkStall::None:
			case ecs::WorkStall::YetToLook: break;
		}
		return {};
	}

	// By name: the ids they come in the order of follow the order the assets loaded in.
	std::string missingNames(const std::vector<ecs::MissingForWork>& missing) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		std::vector<std::string>	 names;
		for (const ecs::MissingForWork& each : missing) {
			names.push_back(
				each.item != 0		  ? registry.labelOf(registry.getDefName(each.item))
				: !each.group.empty() ? assets::RecipeRegistry::labelOf(assets::RecipeInput{.group = each.group})
									  : each.tool
			);
		}
		std::ranges::sort(names);
		const auto repeats = std::ranges::unique(names);
		names.erase(repeats.begin(), repeats.end());
		std::string listed;
		for (const std::string& name : names) {
			listed += (listed.empty() ? "" : ", ") + name;
		}
		return listed;
	}

} // namespace world_sim::adapters
