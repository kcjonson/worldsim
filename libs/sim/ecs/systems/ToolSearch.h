#pragma once

// What every look for a tool a cut takes asks, the decision's and one made again on the way alike, so the two agree about
// what may be got. The places it looks are the rows of the query the fetch chain names.

#include "SpareTools.h"

#include "../InventoryMass.h"

#include <queries/QueryEvaluator.h>

#include <string_view>

namespace ecs {

	/// Which tools a colonist could take for himself: those he has somewhere to put, and of another colonist's those he could
	/// spare.
	struct ToolSearch {
		const World&				 world;
		const Inventory&			 inventory;
		const assets::AssetRegistry& registry;

		[[nodiscard]] bool operator()(uint32_t item) const { return roomForTool(inventory, registry, item); }
		[[nodiscard]] uint32_t operator()(EntityID holder, uint32_t item) const { return toolsToSpare(world, registry, holder, item); }
	};

	/// Ask `request` for one tool of `toolType` within the distance work is done at. `search` and `toolType` outlive it.
	inline void askForTool(queries::QueryRequest& request, std::string_view toolType, const ToolSearch& search, float withinMeters) {
		request.toolType = toolType;
		request.claims.wanted = 1;
		request.withinMeters = withinMeters;
		request.gate = queries::DefinitionGate::of(search);
		request.holders = queries::HolderGate::of(search);
	}

} // namespace ecs
