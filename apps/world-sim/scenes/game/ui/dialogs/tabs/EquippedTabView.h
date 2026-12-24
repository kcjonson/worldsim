#pragma once

// EquippedTabView - the dossier's Equipped tab: the colonist in what they have on, the clothing slots on either side of
// them, and the selected slot in a sidebar, under the outfit they are assigned and over the buttons that copy their
// setup to others and open their conditions. What they carry, the pack on their back included, is the Inventory tab's.
// Built once on mount; update() sets the kept children, and what the player does goes to Args. Its size never changes.

#include "scenes/game/ui/clothing/ClothingSlotBoxes.h"
#include "scenes/game/ui/clothing/ClothingSlotSidebar.h"
#include "scenes/game/ui/clothing/CopyClothingMenu.h"

#include <assets/figure/FigureDef.h>
#include <ecs/EntityID.h>
#include <ecs/components/Body.h>
#include <ecs/figure/WornLooks.h>
#include <outfits/ColonyOutfits.h>
#include <outfits/TypeTicks.h>

#include <sitka/Component.h>
#include <sitka/components/Button.h>
#include <sitka/components/Select.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	class EquippedFigure; // in EquippedTabView.cpp

	// Who the tab draws: a figure def, and the person of it. None of a body or of worn is the def's own.
	struct EquippedPerson {
		std::string					  defName;
		std::optional<ecs::Body>	  body;
		std::optional<ecs::WornLooks> worn;

		bool operator==(const EquippedPerson&) const = default;
	};

	struct EquippedData {
		struct OutfitChoice {
			std::string label;
			std::string value;

			bool operator==(const OutfitChoice&) const = default;
		};

		EquippedPerson						  person;
		std::vector<OutfitChoice>			  outfits;	// Auto first
		std::string							  assigned; // a value of `outfits`
		outfits::BySlot<ClothingSlotBoxData>  slots;
		assets::ClothingSlot				  selected = assets::ClothingSlot::Tops;
		ClothingSlotSidebarData				  sidebar;
		std::string							  name;
		std::vector<CopyClothingMenu::Person> others; // whom their setup can be copied to

		bool operator==(const EquippedData&) const = default;
	};

	class EquippedTabView : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::function<void(const std::string& outfit)>								 onAssign; // a value of `outfits`
			std::function<void(assets::ClothingSlot)>									 onSelect;
			std::function<void(int choice)>												 onChoose; // of the sidebar's
			std::function<void(const std::optional<outfits::TypePath>& at, bool ticked)> onTick;   // `at` none for Nothing
			std::function<void(const std::vector<ecs::EntityID>& colonists)>			 onCopy;
			std::function<void()>														 onConditions;
		};

		explicit EquippedTabView(const Args& args);

		void update(const EquippedData& equipped);

		[[nodiscard]] const char* typeName() const override { return "EquippedTabView"; }

	  protected:
		void onMount() override;

	  private:
		void nameConditions(const std::string& name);

		Args									args;
		std::vector<EquippedData::OutfitChoice> shownOutfits;
		std::vector<CopyClothingMenu::Person>	others;
		sitka::Ref<sitka::Select>				outfit;
		sitka::Ref<sitka::Text>					outfitProbe; // measures an outfit's name, which the field can't cut
		sitka::Ref<ClothingSlotBoxes>			slots;
		sitka::Ref<EquippedFigure>				figure;
		sitka::Ref<ClothingSlotSidebar>			sidebar;
		sitka::Ref<sitka::Button>				copyButton;
		sitka::Ref<sitka::Button>				conditionsButton;
	};

} // namespace world_sim
