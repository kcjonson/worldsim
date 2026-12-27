#pragma once

// StorageConfigDialog - everything about a storage container, a modal sitka::Dialog: its owner's menu and how full it is,
// over two tabs (docs/design/ui/screens/storage-container.md), StorageConfigurationTable and StorageContentsTable. A change
// takes effect at once. It is as large as the larger tab needs with every category open, measured when it opens and held on
// both tabs until it closes. The game runs on while it is open, and update() feeds it from the world every frame.

#include "StorageConfigDialogModel.h"
#include "storage/GarmentPictures.h"
#include "storage/StorageConfigurationTable.h"
#include "storage/StorageContents.h"
#include "storage/StorageContentsTable.h"

#include "scenes/game/ui/adapters/OwnerChoice.h"
#include "scenes/game/ui/components/ChoiceRow.h"
#include "scenes/game/ui/components/FullnessBar.h"

#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <sitka/components/Dialog.h>
#include <sitka/components/TabBar.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <optional>
#include <string>

namespace world_sim {

	using OpenStorageConfigCallback = std::function<void(ecs::EntityID containerId, const std::string& containerDefName)>;

	class StorageConfigDialog {
	  public:
		struct Args {
			// The player closed it: its close button, cancel or a press on the scrim. Not called by close().
			std::function<void()> onClose;
			// Once per (container, item or category) that is short of its own minimum with no source, or only one that needs
			// a tool nobody could have; the toast stack's.
			std::function<void(const std::string& title, const std::string& message)> onNotify;
			// The owner menu's; with none, there is no menu.
			OwnerChosenCallback onOwnerChosen;
			// A garment's or a tool's row in Contents was pressed: close it and open that thing's own panel.
			std::function<void(ecs::EntityID item)> onOpenItem;
		};

		explicit StorageConfigDialog(const Args& args);

		// Its controls' callbacks hold it.
		StorageConfigDialog(const StorageConfigDialog&) = delete;
		StorageConfigDialog& operator=(const StorageConfigDialog&) = delete;
		StorageConfigDialog(StorageConfigDialog&&) = delete;
		StorageConfigDialog& operator=(StorageConfigDialog&&) = delete;
		~StorageConfigDialog() = default;

		// Opens it from `opener` on a container's Configuration; already open, it moves to that container at the size it has.
		void open(sitka::Component& opener, ecs::EntityID containerId, const std::string& containerDefName);
		// The same on its Contents, scrolled to the first row of `itemDefName`.
		void openContents(
			sitka::Component&  opener,
			ecs::EntityID	   containerId,
			const std::string& containerDefName,
			const std::string& itemDefName
		);
		void close();

		[[nodiscard]] bool			isOpen() const { return dialog.get() != nullptr; }
		[[nodiscard]] ecs::EntityID getContainerId() const { return model.containerId(); }

		// Each frame while open.
		void update(ecs::World& world, const assets::AssetRegistry& registry);

	  private:
		void openOn(sitka::Component& opener, ecs::EntityID containerId, const std::string& containerDefName);
		void build(sitka::Dialog& shown);
		void showTitle();
		void showHead(const ecs::World& shownWorld);
		void showTab(const std::string& tabId);
		void showContents();
		void edit(const StorageConfigurationTable::Edit& change);
		void sizeToContent();
		void closed();

		std::function<void()>													  onClose;
		std::function<void(const std::string& title, const std::string& message)> onNotify;
		OwnerChosenCallback														  onOwnerChosen;
		std::function<void(ecs::EntityID item)>									  onOpenItem;

		StorageConfigDialogModel	 model;
		StorageContents				 contents;
		GarmentPictures				 pictures;			 // kept from one opening to the next
		std::string					 titledName;		 // the container's name the dialog's title has
		ecs::World*					 world = nullptr;	 // from update, for the controls' handlers
		const assets::AssetRegistry* registry = nullptr; // the same
		std::optional<std::string>	 contentsAt;		 // the item this opening shows the Contents at; none for Configuration
		bool						 fresh = false;		 // opened or moved, so everything shows after the next refresh
		bool						 sized = false;		 // this opening's size is worked out
		// The player changed something, and its control may show what was chosen rather than what the rules made of it.
		bool stale = false;

		sitka::Ref<sitka::Dialog>			  dialog;
		sitka::Ref<sitka::Component>		  ownerRow; // the menu goes in once the world is read
		sitka::Ref<ChoiceRow>				  owner;
		sitka::Ref<FullnessBar>				  fullness;
		sitka::Ref<sitka::TabBar>			  tabs;
		sitka::Ref<sitka::Text>				  titleProbe;
		sitka::Ref<StorageConfigurationTable> configurationTab;
		sitka::Ref<StorageContentsTable>	  contentsTab;
	};

} // namespace world_sim
