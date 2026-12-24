#pragma once

// Recipe Definition - Data structures for crafting recipes
//
// Recipes define how to transform inputs into outputs at crafting stations.
// See /docs/design/game-systems/colonists/technology-discovery.md for design details.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace assets {

	/// Single input requirement for a recipe: one thing, or any one material of an item group, all of it the same.
	struct RecipeInput {
		std::string			  defName;	 ///< Thing definition name (e.g., "Stone", "Stick"); empty for a group
		uint32_t			  count = 1; ///< Amount required
		std::string			  group;	 ///< Item group name (e.g., "cloth"); empty for a thing
		std::vector<uint32_t> items;	 ///< Interned ids of what it takes: the thing, or the group's materials (populated by RecipeRegistry)

		[[nodiscard]] bool takes(uint32_t item) const { return std::ranges::find(items, item) != items.end(); }

		/// The item a craft made of `material` takes for it: the only one it could, else `material` where that is one of
		/// them; 0 while that isn't settled.
		[[nodiscard]] uint32_t itemOf(uint32_t material) const {
			if (items.size() == 1) {
				return items.front();
			}
			return takes(material) ? material : 0U;
		}
	};

	/// Single output from a recipe
	struct RecipeOutput {
		std::string			  defName;		 ///< Thing definition name (e.g., "AxePrimitive")
		uint32_t			  defNameId = 0; ///< Interned ID (populated by RecipeRegistry)
		uint32_t			  count = 1;	 ///< Amount produced
		std::optional<size_t> madeOf;		 ///< For a garment, the input whose item is its material (populated by RecipeRegistry)
	};

	/// Units of one item a craft takes.
	struct RecipeItem {
		uint32_t item = 0;
		uint32_t count = 0;
	};

	/// Complete recipe definition
	struct RecipeDef {
		// --- Identity ---
		std::string defName;	 ///< Unique recipe ID (e.g., "Recipe_AxePrimitive")
		std::string label;		 ///< Human-readable name (e.g., "Primitive Axe")
		std::string description; ///< Tooltip description

		// --- Requirements ---
		std::vector<RecipeInput> inputs;			   ///< Required input things
		std::string				 stationDefName;	   ///< Required station (e.g., "CraftingArea", "none")
		uint32_t				 stationDefNameId = 0; ///< Interned station ID
		std::string				 skillDefName;		   ///< Skill used (affects quality), optional

		// --- Output ---
		std::vector<RecipeOutput> outputs; ///< Produced things

		// --- Work ---
		float workAmount = 0.0F; ///< Work ticks to complete

		// --- Flags ---
		bool innate = false; ///< If true, all colonists know this from start

		// --- Query Methods ---

		/// Check if this recipe requires no station (can be done anywhere)
		[[nodiscard]] bool isStationless() const { return stationDefName.empty() || stationDefName == "none"; }

		/// Check if this recipe requires any inputs
		[[nodiscard]] bool hasInputs() const { return !inputs.empty(); }

		/// The input a craft has a choice of material for; null when each takes one item only. Inputs with a choice are all
		/// of one group, so one material settles them all.
		[[nodiscard]] const RecipeInput* choice() const {
			const auto found = std::ranges::find_if(inputs, [](const RecipeInput& input) { return input.items.size() > 1; });
			return found != inputs.end() ? &*found : nullptr;
		}

		/// Whether a craft made of `material` knows the item of every input.
		[[nodiscard]] bool isSettledBy(uint32_t material) const {
			return std::ranges::all_of(inputs, [&](const RecipeInput& input) { return input.itemOf(material) != 0; });
		}

		/// Units of `item` a craft made of `material` takes, on however many lines; 0 for an item it doesn't.
		[[nodiscard]] uint32_t countOf(uint32_t item, uint32_t material) const {
			uint32_t count = 0;
			for (const RecipeInput& input : inputs) {
				count += item != 0 && input.itemOf(material) == item ? input.count : 0U;
			}
			return count;
		}

		/// What a craft made of `material` takes, each item once. An input whose item isn't settled is left out.
		[[nodiscard]] std::vector<RecipeItem> itemsFor(uint32_t material) const {
			std::vector<RecipeItem> items;
			for (const RecipeInput& input : inputs) {
				const uint32_t item = input.itemOf(material);
				if (item != 0 && std::ranges::find(items, item, &RecipeItem::item) == items.end()) {
					items.push_back({.item = item, .count = countOf(item, material)});
				}
			}
			return items;
		}

		/// Whether somebody who knows the items `knows(item)` says yes to knows a way to supply every input: a group is known
		/// by any one of its items.
		template <typename Knows>
		[[nodiscard]] bool inputsKnown(Knows&& knows) const {
			return std::ranges::all_of(inputs, [&](const RecipeInput& input) { return std::ranges::any_of(input.items, knows); });
		}

		/// Whether learning `learned`, which `knows` already says yes to, is what made every input known: nothing else known
		/// would do for the input it does for, so a second cloth unlocks nothing.
		template <typename Knows>
		[[nodiscard]] bool isUnlockedBy(uint32_t learned, Knows&& knows) const {
			return inputsKnown(knows) && std::ranges::any_of(inputs, [&](const RecipeInput& input) {
				return input.takes(learned) &&
					   std::ranges::none_of(input.items, [&](uint32_t item) { return item != learned && knows(item); });
			});
		}
	};

} // namespace assets
