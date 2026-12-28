#pragma once

// GameplayBar - the action bar along the bottom of the screen: the Orders, Build, Production and
// Zones dropdowns, each opening its menu upward, then the Work button, which opens the work table, the Conditions button,
// which opens what sets off a change of clothes, the Outfits button, which opens the colony's outfits, the Rooms overlay
// toggle and the wall view button, which steps through the wall views and names the one shown. A panel-surface row
// hugging its buttons, kHeight tall.

#include <sitka/components/Button.h>
#include <sitka/components/DropdownButton.h>
#include <sitka/shapes/Rectangle.h>

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace worldview {
	enum class WallLook : std::uint8_t;
}

namespace world_sim {

	class GameplayBar : public sitka::Rectangle {
	  public:
		static constexpr float kHeight = 48.0F;

		struct Args {
			UI_COMMON_ARGS
			std::function<void(const std::string&)> onOrderSelected; // an order tool: a mark kind's id, or "" for Cancel
			std::function<void(const std::string&)> onProductionSelected;
			std::function<void(const std::string&)> onStructureSelected; // a drawing tool, such as "foundation" or "field"
			std::function<void()>					onWork;				 // opens the work table, as the P hotkey does
			std::function<void()>					onConditions;		 // opens the colony's conditions
			std::function<void()>					onOutfits;			 // opens the colony's outfits
			std::function<void()>					onRoomsToggle;		 // the rooms overlay, as the R hotkey flips it
			std::function<void()>					onWallViewStep;		 // to the next wall view
		};

		explicit GameplayBar(const Args& args);

		void closeAllDropdowns();
		// The Orders menu: {id, label} for each mark kind, then Cancel.
		void setOrderItems(const std::vector<std::pair<std::string, std::string>>& kinds);
		// The Production menu: {defName, label} for each placeable production station.
		void setProductionItems(const std::vector<std::pair<std::string, std::string>>& items);
		// The Rooms toggle's fill follows the overlay, which GameUI pushes so the button and the hotkey agree.
		void setRoomsActive(bool active);
		// The wall view button's label names the view shown: "Short walls" or "Full walls". The button is as wide as
		// the widest of them, so the label changes and nothing in the bar moves.
		void setWallLook(worldview::WallLook look);

		[[nodiscard]] const char* typeName() const override { return "GameplayBar"; }

	  protected:
		void onMount() override;

	  private:
		void tintRooms();

		std::function<void(const std::string&)>	 onOrderSelected;
		std::function<void(const std::string&)>	 onProductionSelected;
		std::function<void(const std::string&)>	 onStructureSelected;
		std::function<void()>					 onWork;
		std::function<void()>					 onConditions;
		std::function<void()>					 onOutfits;
		std::function<void()>					 onRoomsToggle;
		std::function<void()>					 onWallViewStep;
		bool									 roomsActive = false;
		worldview::WallLook						 wallLook; // a game starts with short walls
		std::vector<sitka::Ref<sitka::DropdownButton>> dropdowns;
		sitka::Ref<sitka::DropdownButton>				 orders;
		sitka::Ref<sitka::DropdownButton>				 production;
		sitka::Ref<sitka::Button>						 rooms;
		sitka::Ref<sitka::Button>						 wallView;
	};

} // namespace world_sim
