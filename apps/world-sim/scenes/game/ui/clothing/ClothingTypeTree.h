#pragma once

// ClothingTypeTree - a slot's tree of types as checkboxes: Nothing, then the branches, which fold, down to the garments.
// It shows the rows it is given and says which box was pressed; what a press ticks besides is the owner's to work out.
// It is one Tab stop: up and down go along the boxes, right opens a branch and left folds it.

#include "ClothingTypes.h"

#include <sitka/Component.h>

#include <functional>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace world_sim {

	class ClothingTypeTree : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::function<void(const std::optional<outfits::TypePath>& at, bool ticked)> onTick; // `at` none for Nothing
		};

		explicit ClothingTypeTree(const Args& args);

		/// `of` says whose slot the rows are of. A new one opens at the top branch and every one that is ticked in part; after
		/// that a branch is as the player left it.
		void show(const std::string& of, std::vector<ClothingTypeRow> newRows);

		[[nodiscard]] const char* typeName() const override { return "ClothingTypeTree"; }

	  protected:
		void onMount() override;

	  private:
		void showRows();
		void setOpen(const std::string& row, bool open);
		/// Whether a player's focus is in the tree.
		[[nodiscard]] bool hasFocusOf(int player) const;

		std::function<void(const std::optional<outfits::TypePath>& at, bool ticked)> onTick;
		std::string																	 shownOf;
		std::vector<ClothingTypeRow>												 rows;
		std::unordered_set<std::string>												 opened; // by rowKey
	};

} // namespace world_sim
