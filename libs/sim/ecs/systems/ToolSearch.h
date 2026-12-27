#pragma once

// What every look for a tool a cut takes asks, the decision's and one made again on the way alike, so the two agree about
// what may be got. The places it looks are the rows of the query the fetch chain names.

#include "../Ownership.h"
#include "../components/ChainProgress.h"

#include <queries/QueryEvaluator.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace ecs {

	/// Which tools a colonist could take for himself: those he has somewhere to put, or a spare to part with for.
	struct ToolSearch {
		const World&	 world;
		EntityID		 colonist = kInvalidEntity;
		const Inventory& inventory;

		[[nodiscard]] bool operator()(uint32_t item) const { return canTakeTool(world, colonist, inventory, item); }
	};

	/// Whose tool a look is for.
	enum class ToolsLookedFor : uint8_t { His, Shared };

	/// Ask `request` for one tool of `toolType` within the distance work is done at. `search` and `toolType` outlive it.
	inline void askForTool(
		queries::QueryRequest& request, std::string_view toolType, ToolsLookedFor whose, const ToolSearch& search, float withinMeters
	) {
		request.toolType = toolType;
		request.ownToolOnly = whose == ToolsLookedFor::His;
		request.sharedOnly = true;
		request.claims.wanted = 1;
		request.withinMeters = withinMeters;
		request.gate = queries::DefinitionGate::of(search);
	}

	/// The most tools weighed for one look, nearest first.
	inline constexpr std::size_t kMostToolsWeighed = 64;

	/// Whether `colonist` owns a tool of `toolType` that is none of those `fetching` has given up on: one given to him since.
	[[nodiscard]] inline bool givenAnotherSince(const World& world, EntityID colonist, std::string_view toolType, const ChainProgress& fetching) {
		return std::ranges::any_of(ownTools(world, colonist, toolType), [&fetching](EntityID tool) {
			return std::ranges::find(fetching.givenUpOnTools, tool) == fetching.givenUpOnTools.end();
		});
	}

	/// The looks for a tool of `toolType`, in order: his own while he can get it, then a shared one. One who has given up on his
	/// own and set out for a shared one, as `fetching` says (null when he is after none), looks for that first, so his own coming
	/// back within reach never turns him; a tool given to him since does.
	[[nodiscard]] inline std::span<const ToolsLookedFor>
	toolLooks(const World& world, EntityID colonist, std::string_view toolType, const ChainProgress* fetching) {
		static constexpr std::array kHisFirst{ToolsLookedFor::His, ToolsLookedFor::Shared};
		static constexpr std::array kSharedFirst{ToolsLookedFor::Shared, ToolsLookedFor::His};
		if (!ownsTool(world, colonist, toolType)) {
			return std::span(kSharedFirst).first(1);
		}
		const bool keepsOn = fetching != nullptr && fetching->afterSharedTool && !givenAnotherSince(world, colonist, toolType, *fetching);
		return keepsOn ? kSharedFirst : kHisFirst;
	}

	/// The place of a tool of `toolType` among the rows of a colonist's own laid-by pack (listOwnPack), which they take
	/// before any other: it is theirs already. None when there is none there.
	[[nodiscard]] inline std::optional<PlaceKey>
	toolInPack(std::span<const queries::KnownStorageContainer> ownPack, const assets::AssetRegistry& registry, std::string_view toolType) {
		const auto tool = std::ranges::find_if(ownPack, [&](const queries::KnownStorageContainer& row) { return registry.getToolType(row.item) == toolType; });
		return tool != ownPack.end() ? std::optional(tool->key) : std::nullopt;
	}

} // namespace ecs
