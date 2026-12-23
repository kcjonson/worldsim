#pragma once

// What every look for a tool a cut takes asks, the decision's and one made again on the way alike, so the two agree about
// what may be got. The places it looks are the rows of the query the fetch chain names; a rule about whose tool may be
// taken is asked of the request in askForTool. ToolSearch answers for a kind of tool, never for one of them.

#include "../InventoryMass.h"

#include <queries/QueryEvaluator.h>

#include <string_view>

namespace ecs {

	/// Which tools a colonist could take for himself: those he has somewhere to put.
	struct ToolSearch {
		const Inventory&			 inventory;
		const assets::AssetRegistry& registry;

		[[nodiscard]] bool operator()(uint32_t item) const { return roomForTool(inventory, registry, item); }
	};

	/// Ask `request` for one tool of `toolType` within the distance work is done at. `search` and `toolType` outlive it.
	inline void askForTool(queries::QueryRequest& request, std::string_view toolType, const ToolSearch& search, float withinMeters) {
		request.toolType = toolType;
		request.claims.wanted = 1;
		request.withinMeters = withinMeters;
		request.gate = queries::DefinitionGate::of(search);
	}

} // namespace ecs
