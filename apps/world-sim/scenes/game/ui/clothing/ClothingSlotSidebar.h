#pragma once

// ClothingSlotSidebar - the selected clothing slot, beside ClothingSlotBoxes: its name, what is there, why something asked
// for isn't, the ways it can be set, and its tree of types. Whatever it shows it keeps its size, and scrolls.

#include "ClothingTypeTree.h"
#include "ClothingTypes.h"

#include <sitka/components/RadioGroup.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	struct ClothingSlotSidebarData {
		std::string of;				 // whose slot and which: another one starts at its top, with its tree folded afresh
		std::string heading;		 // the slot's name
		std::string text;			 // what is there; empty for a line left out
		bool		isEmpty = false; // `text` is of nothing being there, and dim
		std::string issue;			 // why something asked for isn't there; empty for none

		std::vector<std::string> choices; // the ways it can be set; none where there is only one
		int						 chosen = 0;
		std::string				 detail; // more about the chosen one; empty for none

		std::vector<ClothingTypeRow> types; // none for no tree

		bool operator==(const ClothingSlotSidebarData&) const = default;
	};

	class ClothingSlotSidebar : public sitka::Rectangle {
	  public:
		struct Args {
			UI_COMMON_ARGS // with a size
																						 std::function<void(int choice)>
																						 onChoose;
			std::function<void(const std::optional<outfits::TypePath>& at, bool ticked)> onTick; // `at` none for Nothing
		};

		explicit ClothingSlotSidebar(const Args& args);

		void show(const ClothingSlotSidebarData& data);

		[[nodiscard]] const char* typeName() const override { return "ClothingSlotSidebar"; }

	  protected:
		void onMount() override;

	  private:
		void showChoices(const ClothingSlotSidebarData& data);

		std::function<void(int choice)>												 onChoose;
		std::function<void(const std::optional<outfits::TypePath>& at, bool ticked)> onTick;
		std::string																	 shownOf;
		std::vector<std::string>													 shownChoices;

		sitka::Ref<sitka::Text>		  heading;
		sitka::Ref<sitka::Component>  about; // what is there and the issue, with room for both
		sitka::Ref<sitka::Text>		  text;
		sitka::Ref<sitka::Component>  issueLine;
		sitka::Ref<sitka::Text>		  issue;
		sitka::Ref<sitka::Component>  choicesBox;
		sitka::Ref<sitka::Text>		  choiceProbe; // measures a choice, which the radio group can't cut
		sitka::Ref<sitka::RadioGroup> choices;
		sitka::Ref<sitka::Text>		  detail;
		sitka::Ref<ClothingTypeTree>  tree;
	};

} // namespace world_sim
