#pragma once

// StorageConfigDialog - a storage container's rules, a modal sitka::Dialog in three columns: the items it
// can hold, grouped by category (expand and collapse, with counts, and under an item a read-only row for
// each owned one in it), a form for a new rule (priority, min
// and max, and the add buttons), and the selected item's rules, each with a delete. A change takes
// effect at once; there is no Apply. It is as wide as its columns and as tall as the taller of the item
// list with every category open and the form, measured when it opens and held until it closes. The game
// runs on while it is open, and update() feeds it from the world every frame.

#include "StorageConfigDialogModel.h"

#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <sitka/components/Checkbox.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/Select.h>
#include <sitka/components/TextInput.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <string>
#include <vector>

namespace world_sim {

	using OpenStorageConfigCallback = std::function<void(ecs::EntityID containerId, const std::string& containerDefName)>;

	class StorageConfigDialog {
	  public:
		struct Args {
			// The player closed it: its close button, cancel or a press on the scrim. Not called by close().
			std::function<void()> onClose;
			// Once per (container, item) when a specific-item rule short of its minimum has no colony-known source;
			// the toast stack's.
			std::function<void(const std::string& title, const std::string& message)> onNotify;
		};

		explicit StorageConfigDialog(const Args& args);

		// Its controls' callbacks hold it.
		StorageConfigDialog(const StorageConfigDialog&) = delete;
		StorageConfigDialog& operator=(const StorageConfigDialog&) = delete;
		StorageConfigDialog(StorageConfigDialog&&) = delete;
		StorageConfigDialog& operator=(StorageConfigDialog&&) = delete;
		~StorageConfigDialog() = default;

		// Opens it from `opener` on a container; already open, it moves to that container at the size it has.
		void open(sitka::Component& opener, ecs::EntityID containerId, const std::string& containerDefName, int player = 0);
		void close();

		[[nodiscard]] bool			isOpen() const { return dialog.get() != nullptr; }
		[[nodiscard]] ecs::EntityID getContainerId() const { return model.containerId(); }

		// Each frame while open.
		void update(ecs::World& world, const assets::AssetRegistry& registry);

	  private:
		[[nodiscard]] std::string title() const;
		void build(sitka::Dialog& shown);
		void showItems();
		void showForm(const AvailableItem* item);
		void showRules();
		void sizeToContent();
		void closed();

		void toggleCategory(int categoryIndex);
		void selectItem(const std::string& defName);
		void addRule();
		void addAll();
		void removeRule(size_t ruleIndex);
		void selectAll();
		void selectNone();

		std::function<void()>													  onClose;
		std::function<void(const std::string& title, const std::string& message)> onNotify;

		StorageConfigDialogModel model;
		std::string				 titledName; // the container's name the dialog's title has
		ecs::World*				 world = nullptr; // from update, for the controls' handlers
		std::vector<int>		 expandedCategories;
		bool					 fresh = false; // opened or moved, so everything shows after the next refresh
		bool					 sized = false; // this opening's size is worked out
		// A control changed the rules or the selection; the item counts and rules show after the next
		// refresh, which reads them from the world.
		bool stale = false;

		sitka::Ref<sitka::Dialog>	   dialog;
		sitka::Ref<sitka::Component> itemList;
		sitka::Ref<sitka::Component> formColumn;
		sitka::Ref<sitka::Component> rulesColumn;
		sitka::Ref<sitka::Text>	   noSelection;
		sitka::Ref<sitka::Component> form;
		sitka::Ref<sitka::Text>	   itemName;
		sitka::Ref<sitka::Select>	   priority;
		sitka::Ref<sitka::TextInput> minAmount;
		sitka::Ref<sitka::TextInput> maxAmount;
		sitka::Ref<sitka::Checkbox>  unlimited;
		sitka::Ref<sitka::Text>	   rulesHeader;
		sitka::Ref<sitka::Text>	   rulesStatus;
		sitka::Ref<sitka::Component> ruleList;
	};

} // namespace world_sim
