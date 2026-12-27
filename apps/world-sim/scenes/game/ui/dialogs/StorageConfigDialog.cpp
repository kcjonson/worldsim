#include "StorageConfigDialog.h"

#include "DialogSize.h"

#include "scenes/game/ui/adapters/StorageAdapter.h"
#include "scenes/game/ui/components/CutText.h"

#include <sitka/Context.h>
#include <sitka/theme/Tokens.h>

#include <string>

namespace world_sim {

	namespace {

		constexpr const char* kConfigurationTab = "storage_configuration";
		constexpr const char* kContentsTab = "storage_contents";

		constexpr float kSectionGap = 6.0F;
		constexpr float kTableWidth = 708.0F; // a long item name whole beside Configuration's other columns
		constexpr float kTitleWidth = kTableWidth - 32.0F; // the dialog's close button is beside it

	} // namespace

	StorageConfigDialog::StorageConfigDialog(const Args& args)
		: onClose(args.onClose),
		  onNotify(args.onNotify),
		  onOwnerChosen(args.onOwnerChosen),
		  onOpenItem(args.onOpenItem) {}

	void StorageConfigDialog::open(sitka::Component& opener, ecs::EntityID containerId, const std::string& containerDefName) {
		contentsAt.reset();
		openOn(opener, containerId, containerDefName);
	}

	void StorageConfigDialog::openContents(
		sitka::Component& opener, ecs::EntityID containerId, const std::string& containerDefName, const std::string& itemDefName
	) {
		contentsAt = itemDefName;
		openOn(opener, containerId, containerDefName);
	}

	void StorageConfigDialog::openOn(sitka::Component& opener, ecs::EntityID containerId, const std::string& containerDefName) {
		if (isOpen()) {
			configurationTab.get()->takeTyped();
		}
		model.setContainer(containerId, containerDefName);
		fresh = true;
		titledName = model.containerName();
		if (isOpen()) {
			showTitle();
			return;
		}
		sized = false;
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "storage_dialog",
				.panelSize = {sitka::kAuto, sitka::kAuto},
				.onClose =
					[this] {
						configurationTab.get()->takeTyped();
						closed();
						if (onClose) {
							onClose();
						}
					},
			}
		);
		if (sitka::Dialog* shown = dialog.get()) {
			build(*shown);
			showTitle();
		}
	}

	void StorageConfigDialog::showTitle() {
		cutToFit(*titleProbe.get(), titledName, kTitleWidth);
		dialog.get()->setTitle(titleProbe.get()->getText());
	}

	void StorageConfigDialog::close() {
		if (sitka::Dialog* shown = dialog.get()) {
			sitka::Context&			  context = *shown->getContext();
			const sitka::Ref<sitka::Dialog> entry = dialog;
			closed();
			context.closeOverlay(entry);
		}
	}

	void StorageConfigDialog::closed() {
		dialog = {};
		model.clear();
		world = nullptr;
		registry = nullptr;
	}

	void StorageConfigDialog::build(sitka::Dialog& shown) {
		const sitka::Ref<sitka::Component> head = shown.content().addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kSectionGap}}
		);
		ownerRow = head.addChild<sitka::Component>(
			{.visible = static_cast<bool>(onOwnerChosen),
			 .layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column}}
		);
		titleProbe = head.addChild<sitka::Text>({.visible = false, .style = sitka::styles::text::title});
		fullness = head.addChild<FullnessBar>({.id = "storage_dialog_fullness"});
		tabs = shown.content().addChild<sitka::TabBar>({
			.id = "storage_tabs",
			.tabs = {{.id = kConfigurationTab, .label = "Configuration"}, {.id = kContentsTab, .label = "Contents"}},
			.onSelect = [this](const std::string& tabId) { showTab(tabId); },
		});
		configurationTab = shown.content().addChild<StorageConfigurationTable>({
			.id = "storage_configuration_table",
			.layout = {.flexGrow = 1.0F},
			.model = &model,
			.onEdit = [this](const StorageConfigurationTable::Edit& change) { edit(change); },
		});
		contentsTab = shown.content().addChild<StorageContentsTable>(
			{.id = "storage_contents_table",
			 .visible = false,
			 .layout = {.flexGrow = 1.0F},
			 .contents = &contents,
			 .pictures = &pictures,
			 .onOpenItem = onOpenItem}
		);
	}

	void StorageConfigDialog::edit(const StorageConfigurationTable::Edit& change) {
		if (world != nullptr) {
			change(model, *world);
			stale = true;
		}
	}

	void StorageConfigDialog::update(ecs::World& newWorld, const assets::AssetRegistry& newRegistry) {
		if (!isOpen()) {
			return;
		}
		world = &newWorld;
		registry = &newRegistry;
		const bool isChanged = model.refresh(newWorld, newRegistry, dialog.get()->getContext()->getClock().now());
		// Its owner is read from the world, and can change while it is open.
		if (model.containerName() != titledName) {
			titledName = model.containerName();
			showTitle();
		}
		showHead(newWorld);

		// A toast once per (container, item or category) that is short of its own minimum and just lost its source, or
		// waits on a tool; the model de-dupes.
		if (onNotify) {
			for (const UnobtainableItem& item : model.newlyUnobtainableItems()) {
				if (item.missingTool.empty()) {
					onNotify("No known source", item.label + " - no colonist has seen a source. Take direct control to fetch it.");
				} else {
					onNotify(kMissingToolHeading, missingToolText(item));
				}
			}
		}

		if (fresh) {
			fresh = false;
			stale = false;
			configurationTab.get()->openEveryCategory();
			configurationTab.get()->show();
			contentsTab.get()->openEveryCategory();
			showContents();
			if (!sized) {
				sizeToContent();
			}
			showTab(contentsAt ? kContentsTab : kConfigurationTab);
			if (contentsAt) {
				contentsTab.get()->reveal(*contentsAt);
			}
			return;
		}
		if (contentsTab.get()->isVisible() && contents.refresh(newWorld, newRegistry, model.containerId(), model.containerDefName())) {
			contentsTab.get()->show();
		}
		if (isChanged || stale) {
			configurationTab.get()->show();
		}
		stale = false;
	}

	void StorageConfigDialog::showHead(const ecs::World& shownWorld) {
		fullness.get()->show(adapters::storageFullness(shownWorld, model.containerId()));
		if (!onOwnerChosen) {
			return;
		}
		const ChoiceSlot choice = ownerChoice(shownWorld, model.containerId(), onOwnerChosen);
		if (ChoiceRow* menu = owner.get()) {
			menu->show(choice);
			return;
		}
		owner = ownerRow.addChild<ChoiceRow>({.id = "storage_dialog_owner", .choice = choice});
	}

	void StorageConfigDialog::showTab(const std::string& tabId) {
		tabs.get()->setSelectedId(tabId);
		const bool isContents = tabId == kContentsTab;
		configurationTab.get()->setVisible(!isContents);
		contentsTab.get()->setVisible(isContents);
		if (isContents) {
			showContents();
		}
	}

	void StorageConfigDialog::showContents() {
		if (world != nullptr) {
			(void)contents.refresh(*world, *registry, model.containerId(), model.containerDefName());
			contentsTab.get()->show();
		}
	}

	void StorageConfigDialog::sizeToContent() {
		DialogSize size(*dialog.get());
		// The width the rows of either wrap in, once the dialog has it.
		configurationTab.get()->setMinSize({kTableWidth, sitka::kAuto});
		contentsTab.get()->setMinSize({kTableWidth, sitka::kAuto});
		showTab(kConfigurationTab);
		size.measure({configurationTab.get()->scroller()});
		showTab(kContentsTab);
		size.measure({contentsTab.get()->scroller()});
		configurationTab.get()->setMinSize({});
		contentsTab.get()->setMinSize({});
		size.hold();
		sized = true;
	}

} // namespace world_sim
