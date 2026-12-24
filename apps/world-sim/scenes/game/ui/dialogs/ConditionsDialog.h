#pragma once

// ConditionsDialog - what sets off a change of clothes: the conditions the colony has set up, in order, and the outfits each
// triggers, or one colonist's list, with what differs from the colony's outlined. A modal dialog over the game. The rows are
// ConditionsModel's and every action goes through it; this shows them.
//
// See docs/design/game-systems/colonists/clothing/screens.md (Conditions).

#include "ConditionsModel.h"

#include "scenes/game/ui/clothing/CopyClothingMenu.h"
#include "scenes/game/ui/dialogs/conditions/ConditionHoursMenu.h"
#include "scenes/game/ui/dialogs/conditions/ConditionOutfitMenu.h"
#include "scenes/game/ui/dialogs/conditions/ConditionPicker.h"
#include "scenes/game/ui/dialogs/conditions/ConditionRow.h"

#include <assets/Entries.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <sitka/components/Button.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/Select.h>
#include <sitka/shapes/Text.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace world_sim {

	class ConditionsDialog {
	  public:
		struct Args {
			std::span<const assets::WorkRow> workRows; // outlives the dialog
			// The player closed it: its close button, cancel or a press on the scrim. Not called by close().
			std::function<void()> onClose;
		};

		explicit ConditionsDialog(const Args& args);

		// Its controls' callbacks hold it.
		ConditionsDialog(const ConditionsDialog&) = delete;
		ConditionsDialog& operator=(const ConditionsDialog&) = delete;
		ConditionsDialog(ConditionsDialog&&) = delete;
		ConditionsDialog& operator=(ConditionsDialog&&) = delete;
		~ConditionsDialog() = default;

		// Opens it from `opener` on the colony's list, or a colonist's. Already open, it only turns to that one.
		void open(sitka::Component& opener, std::optional<ecs::EntityID> colonist, int player = 0);
		void close();

		[[nodiscard]] bool isOpen() const { return dialog.get() != nullptr; }

		// Each frame while open.
		void update(ecs::World& world, float deltaTime);

	  private:
		void build(sitka::Dialog& shown);
		void addFooter(sitka::Component& content);
		void sizeToContent();
		void showWhose();
		void showRows();
		[[nodiscard]] ConditionRow& rowAt(std::size_t place) const;
		void openDetail(outfits::ConditionId id, sitka::Component& opener, int player);
		void openOutfits(outfits::ConditionId id, sitka::Component& opener, int player);
		void openAdd();
		void openCopy();
		void showMenus();
		void closeMenus();
		// The place a drag just past the first row or the last goes to: theirs. None anywhere else.
		[[nodiscard]] std::optional<std::size_t> endPlaceFor(const sitka::Drag& drag) const;
		void									 showEndMark(const sitka::Drag* drag);
		// A row dragged to the list's top or bottom scrolls it, and one the keys carry is kept in view.
		void followDrag(float deltaTime);
		void bringIntoView(const sitka::Component& row);
		void closed();

		std::function<void()> onClose;

		ConditionsModel						model;
		bool								sized = false; // this opening's size is worked out
		std::optional<outfits::ConditionId> added;		   // to bring into view once it has a row
		std::optional<outfits::ConditionId> menuFor;	   // whose menu is open
		std::vector<ConditionsModel::Colonist> peopleShown;
		std::optional<ecs::EntityID>		   whoseShown; // none for everyone's

		sitka::Ref<sitka::Component> dragged; // the row's box, while it is, and the list's scroll as it was picked up
		float						 draggedFrom = 0.0F;

		sitka::Ref<sitka::Dialog>		dialog;
		sitka::Ref<sitka::Select>		whose;
		sitka::Ref<sitka::Text>			whoseProbe; // measures a name, which the field can't cut
		sitka::Ref<sitka::Component>	pane; // the rows and Add condition under them
		sitka::Ref<sitka::Component>	rows;
		sitka::Ref<sitka::Component>	noRows;
		sitka::Ref<sitka::Button>		addButton;
		sitka::Ref<sitka::Component>	footer; // a colonist's only
		sitka::Ref<sitka::Button>		copyButton;
		sitka::Ref<sitka::Button>		sameButton;
		sitka::Ref<ConditionOutfitMenu> outfitMenu;
		sitka::Ref<ConditionHoursMenu>	hoursMenu;
		sitka::Ref<CopyClothingMenu>	copyMenu;
		ConditionPicker					picker;
	};

} // namespace world_sim
