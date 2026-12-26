#pragma once

// OutfitsDialog - the colony's outfits: a list of them, and the open one's name and slots, laid out as the Equipped tab
// lays out a colonist's, with a dummy where the colonist stands. A modal dialog over the game. What it shows is
// OutfitsModel's and every action goes through it. No people here, and nothing of when an outfit is worn.
//
// See docs/design/game-systems/colonists/clothing/screens.md (Outfits).

#include "OutfitsModel.h"

#include <ecs/World.h>

#include <sitka/components/Dialog.h>
#include <sitka/components/TextInput.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <optional>
#include <string>

namespace world_sim {

	class OutfitsDialog {
	  public:
		struct Args {
			// The player closed it: its close button, cancel or a press on the scrim. Not called by close().
			std::function<void()> onClose;
		};

		explicit OutfitsDialog(const Args& args);

		// Its controls' callbacks hold it.
		OutfitsDialog(const OutfitsDialog&) = delete;
		OutfitsDialog& operator=(const OutfitsDialog&) = delete;
		OutfitsDialog(OutfitsDialog&&) = delete;
		OutfitsDialog& operator=(OutfitsDialog&&) = delete;
		~OutfitsDialog() = default;

		void open(sitka::Component& opener, int newPlayer = 0);
		void close();

		[[nodiscard]] bool isOpen() const { return dialog.get() != nullptr; }

		// Each frame while open.
		void update(ecs::World& world);

	  private:
		void build(sitka::Dialog& shown);
		void addList(const sitka::Ref<sitka::Component>& columns);
		void addOutfit(const sitka::Ref<sitka::Component>& columns);
		void sizeToContent();
		void showList();
		void showOutfit();
		void showName(const OutfitsModel::Open& outfit);
		// Calls the open outfit what is typed, if it can be; the field then shows what it is called.
		void takeName();
		void makeAndName(void (OutfitsModel::*make)());
		void closed();

		std::function<void()> onClose;

		OutfitsModel	  model;
		int				  player = 0;
		bool			  sized = false;  // this opening's size is worked out
		bool			  toName = false; // the open outfit is new, and typing names it
		bool			  nameStale = true;
		OutfitsModel::Row named;	  // whose name the field was made with
		std::string		  nameBefore; // what the field held then

		sitka::Ref<sitka::Dialog>		dialog;
		sitka::Ref<sitka::Component>	list; // the outfits and New outfit under them
		sitka::Ref<sitka::Component>	rows;
		sitka::Ref<sitka::Component>	noRows;
		sitka::Ref<sitka::Text>			rowProbe; // measures a name, which a row can't cut
		sitka::Ref<sitka::Component>	pane;	  // the open outfit
		sitka::Ref<sitka::Component>	nameBox;
		sitka::Ref<sitka::TextInput>	name;
		sitka::Ref<ClothingSlotBoxes>	slots;
		sitka::Ref<ClothingFigure>		dummy;
		sitka::Ref<ClothingSlotSidebar> sidebar;
	};

} // namespace world_sim
