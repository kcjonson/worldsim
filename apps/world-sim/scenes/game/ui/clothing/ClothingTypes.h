#pragma once

// A clothing slot's tree of types as the player reads it: the rows of its checkboxes, Nothing first, and the short name
// of what is ticked there. A colonist's own slots and an outfit's read the same.
// See /docs/design/game-systems/colonists/clothing/slots.md (The tree of types).

#include <assets/figure/GarmentTypes.h>
#include <outfits/TypeTicks.h>

#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	struct ClothingTypeRow {
		std::optional<outfits::TypePath> at; ///< none for Nothing
		std::string						 label;
		outfits::TickState				 state = outfits::TickState::Unticked;
		int								 depth = 0;
		bool							 hasTypesUnder = false;

		bool operator==(const ClothingTypeRow&) const = default;
	};

	/// Every row of the tree, folded or not, each branch before what is under it.
	[[nodiscard]] std::vector<ClothingTypeRow> clothingTypeRows(const assets::GarmentType& types, const outfits::TypeTicks& ticks);

	/// What is ticked, by its broadest names: a branch ticked whole is itself alone. Nothing isn't in it.
	[[nodiscard]] std::vector<std::string> tickedTypes(const assets::GarmentType& types, const outfits::TypeTicks& ticks);

	/// The same on one line, Nothing last: "Coats, Padded Jacket, Nothing". Empty with no box ticked.
	[[nodiscard]] std::string tickedLine(const assets::GarmentType& types, const outfits::TypeTicks& ticks);

	/// Types as outfits::describe takes what was asked for: "warm gloves or mittens". Past three, the first two and how many
	/// more.
	[[nodiscard]] std::string askedForText(std::vector<std::string> types);

} // namespace world_sim
