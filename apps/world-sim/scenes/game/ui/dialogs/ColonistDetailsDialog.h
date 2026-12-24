#pragma once

// ColonistDetailsDialog - a colonist's dossier, a non-modal sitka::Dialog: a header band (the Avatar and a
// 2x2 Stat grid) over nine tabs, Bio, Needs, Skills, Social, Equipped, Inventory, Memory, Tasks and Log, and a
// footer of Close, Work Priorities and Draft. Only the selected tab's view is mounted. It is 760 wide and as tall
// as its tallest tab needs, measured when it opens and held until it closes, whatever tab or colonist it then
// shows. Inventory, Tasks and Log, lists that grow with what the colonist has, knows and has thought, aren't
// measured: they fill the tab area the others set, and scroll. The game runs on while it is open, and update() feeds it from
// the world every frame.

#include "ColonistDetailsModel.h"
#include "EquippedModel.h"
#include "tabs/BioTabView.h"
#include "tabs/EquippedTabView.h"
#include "tabs/InventoryTabView.h"
#include "tabs/LogTabView.h"
#include "tabs/MemoryTabView.h"
#include "tabs/NeedsTabView.h"
#include "tabs/SkillsTabView.h"
#include "tabs/SocialTabView.h"
#include "tabs/TasksTabView.h"

#include "scenes/game/ui/models/OwnedElsewhereModel.h"

#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <theme/Avatar.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/Stat.h>
#include <sitka/components/TabBar.h>

#include <functional>
#include <string>

namespace world_sim {

	class ColonistDetailsDialog {
	  public:
		struct Args {
			// What the Bio tab names a colonist's trait ids by: the traits the world's colonists were rolled from.
			const assets::TraitRegistry& traits;
			// The player closed it: its close button, cancel or the footer's Close. Not called by close().
			std::function<void()> onClose;
			std::function<void(ecs::EntityID)> onWorkPriorities; // the footer's, for the colonist shown
			std::function<void(ecs::EntityID)> onConditions;	 // the Equipped tab's, for the same
		};

		explicit ColonistDetailsDialog(const Args& args);

		// Its tabs' callbacks hold it.
		ColonistDetailsDialog(const ColonistDetailsDialog&) = delete;
		ColonistDetailsDialog& operator=(const ColonistDetailsDialog&) = delete;
		ColonistDetailsDialog(ColonistDetailsDialog&&) = delete;
		ColonistDetailsDialog& operator=(ColonistDetailsDialog&&) = delete;
		~ColonistDetailsDialog() = default;

		// Opens it from `opener` on a colonist's Bio tab; already open, it moves to that colonist at the size it has. Over
		// a modal dialog (`overDialog`) it is one itself, so the keys are its own and go back to the other as it closes.
		void open(sitka::Component& opener, ecs::EntityID colonistId, bool overDialog = false, int player = 0);
		void close();

		[[nodiscard]] bool			isOpen() const { return dialog.get() != nullptr; }
		[[nodiscard]] ecs::EntityID getColonistId() const { return colonistId; }

		// Each frame while open. The world is non-const for GoalTaskRegistry's queries.
		void update(ecs::World& world, float deltaTime);

	  private:
		void build(sitka::Dialog& shown);
		void showTab(const std::string& tabId);
		void mountTab(const std::string& tabId);
		void sizeToContent();
		void showHeader();
		void feedTab();
		void closed();

		std::function<void()> onClose;
		std::function<void(ecs::EntityID)> onWorkPriorities;
		std::function<void(ecs::EntityID)> onConditions;
		ecs::EntityID		  colonistId{0};
		std::string			  currentTab;
		std::string			  avatarSeed;
		bool				  fresh = false; // opened or moved since the last feed
		bool				  sized = false; // this opening's size is worked out
		ColonistDetailsModel  model;
		// Built only while the Log tab is shown.
		ThoughtLogModel thoughtLog;
		// Read only while the Equipped tab is shown.
		EquippedModel equippedModel;
		// Read only while the Inventory tab is shown.
		OwnedElsewhereModel ownedElsewhere;

		sitka::Ref<sitka::Dialog>	   dialog;
		sitka::Ref<sitka::Component> avatarSlot;
		sitka::Ref<theme::Avatar> avatar;
		sitka::Ref<sitka::Stat>	   ageStat;
		sitka::Ref<sitka::Stat>	   moodStat;
		sitka::Ref<sitka::TabBar>	   tabBar;
		sitka::Ref<sitka::Component> tabArea;
		sitka::Ref<sitka::Component> tabView;

		sitka::Ref<BioTabView>	   bioTab;
		sitka::Ref<NeedsTabView>  needsTab;
		sitka::Ref<SkillsTabView> skillsTab;
		sitka::Ref<SocialTabView> socialTab;
		sitka::Ref<EquippedTabView> equippedTab;
		sitka::Ref<InventoryTabView> inventoryTab;
		sitka::Ref<MemoryTabView> memoryTab;
		sitka::Ref<TasksTabView>  tasksTab;
		sitka::Ref<LogTabView>	   logTab;
	};

} // namespace world_sim
