#pragma once

// What every look for a tool a cut takes asks, the decision's and one made again on the way alike, so the two agree about
// what may be got. The places it looks are the rows of the query the fetch chain names.

#include "../InventoryMass.h"

#include <queries/QueryEvaluator.h>

#include <algorithm>
#include <optional>
#include <span>
#include <string_view>

namespace ecs {

	/// Which tools a colonist could take for himself: those he has somewhere to put.
	struct ToolSearch {
		const Inventory&			 inventory;
		const assets::AssetRegistry& registry;

		[[nodiscard]] bool operator()(uint32_t item) const { return roomForTool(inventory, registry, item); }
	};

	/// Ask `request` for one tool of `toolType` within the distance work is done at: his own when he owns one, wherever it is,
	/// else a shared one. `search` and `toolType` outlive it.
	inline void askForTool(queries::QueryRequest& request, std::string_view toolType, const ToolSearch& search, float withinMeters) {
		request.toolType = toolType;
		request.sharedOnly = true;
		request.claims.wanted = 1;
		request.withinMeters = withinMeters;
		request.gate = queries::DefinitionGate::of(search);
	}

	/// The place of a tool of `toolType` among the rows of a colonist's own laid-by pack (listOwnPack), which they take
	/// before any other: it is theirs already. None when there is none there.
	[[nodiscard]] inline std::optional<PlaceKey>
	toolInPack(std::span<const queries::KnownStorageContainer> ownPack, const assets::AssetRegistry& registry, std::string_view toolType) {
		const auto tool = std::ranges::find_if(ownPack, [&](const queries::KnownStorageContainer& row) { return registry.getToolType(row.item) == toolType; });
		return tool != ownPack.end() ? std::optional(tool->key) : std::nullopt;
	}

} // namespace ecs
