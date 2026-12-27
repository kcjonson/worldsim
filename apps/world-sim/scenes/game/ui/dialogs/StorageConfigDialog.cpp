#include "StorageConfigDialog.h"

#include "DialogSize.h"
#include "tabs/ItemNameLine.h"

#include "scenes/game/ui/adapters/StorageAdapter.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Button.h>
#include <sitka/components/ListRow.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	namespace {

		constexpr const char* kConfigurationTab = "storage_configuration";
		constexpr const char* kContentsTab = "storage_contents";

		constexpr float kColumnGap = 12.0F;
		constexpr float kLeftColumnWidth = 200.0F;
		constexpr float kCentreColumnWidth = 264.0F; // the form's Max field with Unlimited beside it
		constexpr float kRightColumnWidth = 200.0F;
		constexpr float kIndentWidth = 16.0F;
		constexpr float kFieldLabelWidth = 80.0F;
		constexpr float kSelectWidth = 120.0F;
		constexpr float kAmountWidth = 80.0F;
		constexpr float kDeleteSize = 24.0F;
		constexpr float kSectionGap = 6.0F;
		constexpr float kOwnedPad = 8.0F; // ListRow's, so an owned row lines up under its item
		constexpr float kScrollbarReserve = 16.0F; // so a count never sits under the scrollbar
		constexpr float kConfigurationWidth =
			kLeftColumnWidth + kScrollbarReserve + kCentreColumnWidth + kRightColumnWidth + 2.0F * kColumnGap;

		sitka::Style heading(const sitka::Theme& theme) {
			return world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textDim});
		}

		sitka::Style body(const sitka::Theme& theme, sitka::ColorToken color = tokens::color::text) {
			return world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = color});
		}

		sitka::Style smallPrint(const sitka::Theme& theme, sitka::ColorToken color) {
			return world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = color});
		}

		std::string priorityValue(ecs::StoragePriority priority) {
			switch (priority) {
				case ecs::StoragePriority::Critical:
					return "critical";
				case ecs::StoragePriority::High:
					return "high";
				case ecs::StoragePriority::Low:
					return "low";
				default:
					return "medium";
			}
		}

		ecs::StoragePriority priorityOf(const std::string& value) {
			if (value == "critical") {
				return ecs::StoragePriority::Critical;
			}
			if (value == "high") {
				return ecs::StoragePriority::High;
			}
			if (value == "low") {
				return ecs::StoragePriority::Low;
			}
			return ecs::StoragePriority::Medium;
		}

		uint32_t amountOf(const std::string& text) {
			try {
				return static_cast<uint32_t>(std::stoul(text));
			} catch (...) {
				return 0;
			}
		}

		// A row of the item list: a category's header, one of its items, or an owned one of an item.
		struct ItemLine {
			std::string key;
			std::string label;
			std::string trailing;
			bool		selected = false;
			bool		dim = false;
			float		indent = 0.0F;
			int			category = -1; // a header's category index
			std::string defName;	   // an item's
			std::optional<OwnedItem> owned{}; // an owned one's, under its item
		};

		sitka::ColorToken sourceColor(SourceState state) {
			switch (state) {
				case SourceState::Known:
					return tokens::color::statusOk;
				case SourceState::NoneToHaul:
				case SourceState::NoRoom:
					return tokens::color::textDim;
				case SourceState::NeedsTool:
				case SourceState::Owned:
				case SourceState::Unknown:
					break;
			}
			return tokens::color::statusCrit;
		}

		// One rule: its summary, priority and amounts, and for a specific item whether the colony has a
		// source, beside a delete.
		class RuleRow : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
			};

			[[nodiscard]] const char* typeName() const override { return "RuleRow"; }

			void setRule(const DisplayRule& rule, std::function<void()> onRemove) {
				const sitka::Theme& theme = getContext()->getTheme();
				summary.get()->setText(rule.isWildcard ? "* " + rule.label : rule.label);
				std::string amounts = ecs::storagePriorityToString(rule.priority);
				if (rule.minAmount > 0) {
					amounts += ", Min: " + std::to_string(rule.minAmount);
				}
				amounts += rule.maxAmount > 0 ? ", Max: " + std::to_string(rule.maxAmount) : std::string(", Unlimited");
				details.get()->setText(amounts);
				// A wildcard names no single item to source, so it shows nothing.
				source.get()->setVisible(!rule.isWildcard);
				// With no line, the last text stays unpainted and keeps its room.
				source.get()->setFade(rule.hasSourceLine ? 1.0F : 0.0F);
				if (!rule.isWildcard && (rule.hasSourceLine || !shown) && shown != rule.source) {
					shown = rule.source;
					source.get()->setText(sourceLineText(*shown));
					source.get()->setStyle(smallPrint(theme, sourceColor(shown->state)));
				}
				remove.get()->setOnPress(std::move(onRemove));
			}

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				sitka::Layout		 row = getLayout();
				row.display = sitka::Display::Flex;
				row.gap = 4.0F;
				row.alignItems = sitka::AlignItems::Start;
				setLayout(row);
				sitka::Ref<sitka::Component> text = addChild<sitka::Component>({
					.size = {0.0F, sitka::kAuto},
					.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 1.0F, .flexGrow = 1.0F},
				});
				summary = text.addChild<sitka::Text>({.style = body(theme), .wrap = true});
				details = text.addChild<sitka::Text>({.style = smallPrint(theme, tokens::color::textDim), .wrap = true});
				source = text.addChild<sitka::Text>({.style = smallPrint(theme, tokens::color::statusCrit), .wrap = true});
				remove = addChild<sitka::Button>({.size = {kDeleteSize, kDeleteSize}, .icon = "close", .controlSize = sitka::ControlSize::Sm});
			}

		  private:
			sitka::Ref<sitka::Text>	summary;
			sitka::Ref<sitka::Text>	details;
			sitka::Ref<sitka::Text>	source;
			sitka::Ref<sitka::Button> remove;
			std::optional<ItemSource> shown;
		};

		// Somebody's things of the item above: read only, as no rule can name one. A long name is cut short of its owner.
		class OwnedRow : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
			};

			[[nodiscard]] const char* typeName() const override { return "OwnedRow"; }

			void show(const OwnedItem& item) { name.get()->setName(item.name, item.count); }

		  protected:
			void onMount() override {
				const sitka::Theme& theme = getContext()->getTheme();
				setSize({getSizeSpec().width, sitka::sizeMetrics(theme, sitka::ControlSize::Sm).controlHeight});
				sitka::Layout row = getLayout();
				row.display = sitka::Display::Flex;
				row.flexDirection = sitka::FlexDirection::Column;
				row.justifyContent = sitka::JustifyContent::Center;
				row.padding = {0.0F, kOwnedPad, 0.0F, kOwnedPad + 2.0F * kIndentWidth};
				setLayout(row);
				name = addChild<tabs::ItemNameLine>({.textStyle = body(theme, tokens::color::textDim)});
			}

		  private:
			sitka::Ref<tabs::ItemNameLine> name;
		};

		sitka::Ref<sitka::Component> fieldRow(const sitka::Ref<sitka::Component>& parent, const sitka::Theme& theme, const char* label) {
			sitka::Ref<sitka::Component> row = parent.addChild<sitka::Component>(
				{.layout = {.display = sitka::Display::Flex, .gap = 4.0F, .alignItems = sitka::AlignItems::Center}}
			);
			row.addChild<sitka::Text>({.size = {kFieldLabelWidth, sitka::kAuto}, .style = body(theme), .text = label});
			return row;
		}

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
		model.setContainer(containerId, containerDefName);
		// Every category opens expanded, once the next refresh has them.
		expandedCategories.clear();
		fresh = true;
		titledName = model.containerName();
		if (sitka::Dialog* shown = dialog.get()) {
			shown->setTitle(titledName);
			return;
		}
		sized = false;
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "storage_dialog",
				.title = titledName,
				.panelSize = {sitka::kAuto, sitka::kAuto},
				.onClose =
					[this] {
						closed();
						if (onClose) {
							onClose();
						}
					},
			}
		);
		if (sitka::Dialog* shown = dialog.get()) {
			build(*shown);
		}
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
		fullness = head.addChild<FullnessBar>({.id = "storage_dialog_fullness"});
		tabs = shown.content().addChild<sitka::TabBar>({
			.id = "storage_tabs",
			.tabs = {{.id = kConfigurationTab, .label = "Configuration"}, {.id = kContentsTab, .label = "Contents"}},
			.onSelect = [this](const std::string& tabId) { showTab(tabId); },
		});
		configurationTab = shown.content().addChild<sitka::Component>({
			.size = {sitka::kAuto, 0.0F},
			.layout = {.display = sitka::Display::Flex, .gap = kColumnGap, .flexGrow = 1.0F},
		});
		buildConfiguration(configurationTab);
		contentsTab = shown.content().addChild<StorageContentsTable>(
			{.id = "storage_contents_table",
			 .visible = false,
			 .layout = {.flexGrow = 1.0F},
			 .contents = &contents,
			 .pictures = &pictures,
			 .onOpenItem = onOpenItem}
		);
	}

	void StorageConfigDialog::buildConfiguration(const sitka::Ref<sitka::Component>& columns) {
		const sitka::Theme&			 theme = columns.get()->getContext()->getTheme();
		const sitka::Layout			 stack{.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 4.0F};

		// The items, by category.
		itemList = columns.addChild<sitka::Component>({
			.id = "storage_items",
			.size = {kLeftColumnWidth + kScrollbarReserve, sitka::kAuto},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {0.0F, kScrollbarReserve, 0.0F, 0.0F}},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});

		// The new rule's form, under the bulk actions.
		sitka::Layout centreLayout = stack;
		centreLayout.flexGrow = 1.0F;
		formColumn = columns.addChild<sitka::Component>(
			{.id = "storage_form",
			 .size = {kCentreColumnWidth, sitka::kAuto},
			 .layout = centreLayout,
			 .overflow = sitka::Overflow::Scroll,
			 .pointerEvents = sitka::PointerEvents::Auto} // for the wheel between what is in it
		);
		const sitka::Ref<sitka::Component> bulk =
			formColumn.addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = 4.0F, .alignItems = sitka::AlignItems::Center}});
		bulk.addChild<sitka::Button>({.label = "Select All", .controlSize = sitka::ControlSize::Sm, .onPress = [this] { selectAll(); }});
		bulk.addChild<sitka::Button>({.label = "None", .controlSize = sitka::ControlSize::Sm, .onPress = [this] { selectNone(); }});
		noSelection = formColumn.addChild<sitka::Text>(
			{.margin = {kSectionGap, 0.0F, 0.0F, 0.0F},
			 .style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::textDim}),
			 .text = "Select an item to configure"}
		);
		form = formColumn.addChild<sitka::Component>({.visible = false, .layout = stack});
		itemName = form.addChild<sitka::Text>(
			{.margin = {kSectionGap, 0.0F, 0.0F, 0.0F},
			 .style = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::textBright})}
		);
		form.addChild<sitka::Text>({.margin = {kSectionGap, 0.0F, 0.0F, 0.0F}, .style = heading(theme), .text = "ADD RULE"});
		priority = fieldRow(form, theme, "Priority:")
					   .addChild<sitka::Select>({
						   .id = "storage_priority",
						   .size = {kSelectWidth, sitka::kAuto},
						   .options =
							   {
								   {.label = "Critical", .value = "critical"},
								   {.label = "High", .value = "high"},
								   {.label = "Medium", .value = "medium"},
								   {.label = "Low", .value = "low"},
							   },
						   .value = "medium",
						   .onChange = [this](const std::string& value) { model.setPriority(priorityOf(value)); },
					   });
		minAmount = fieldRow(form, theme, "Min:")
						.addChild<sitka::TextInput>({
							.id = "storage_min",
							.size = {kAmountWidth, sitka::kAuto},
							.text = "0",
							.placeholder = "0",
							.onChange = [this](const std::string& value) { model.setMinAmount(amountOf(value)); },
						});
		const sitka::Ref<sitka::Component> maxRow = fieldRow(form, theme, "Max:");
		maxAmount = maxRow.addChild<sitka::TextInput>({
			.size = {kAmountWidth, sitka::kAuto},
			.text = "0",
			.placeholder = "0",
			.onChange = [this](const std::string& value) { model.setMaxAmount(amountOf(value)); },
		});
		unlimited = maxRow.addChild<sitka::Checkbox>({
			.label = "Unlimited",
			.checked = true,
			.onChange = [this](bool checked) {
				model.setUnlimited(checked);
				if (sitka::TextInput* input = maxAmount.get()) {
					input->setEnabled(!checked);
				}
			},
		});
		// Quality isn't simulated yet, so each offers only Any.
		for (const char* label : {"Min Quality:", "Max Quality:"}) {
			form.addChild<sitka::Text>(
				{.margin = {kSectionGap, 0.0F, 0.0F, 0.0F}, .style = body(theme, tokens::color::textDim), .text = label}
			);
			form.addChild<sitka::Select>({
				.size = {kSelectWidth, sitka::kAuto},
				.layout = {.alignSelf = sitka::AlignItems::Start},
				.options = {{.label = "Any", .value = "any"}},
				.value = "any",
			});
		}
		const sitka::Ref<sitka::Component> actions = form.addChild<sitka::Component>({
			.margin = {kSectionGap, 0.0F, 0.0F, 0.0F},
			.layout = {.display = sitka::Display::Flex, .gap = 8.0F, .alignItems = sitka::AlignItems::Center},
		});
		actions.addChild<sitka::Button>(
			{.id = "storage_add_rule", .label = "Add Rule", .variant = sitka::ButtonVariant::Primary, .onPress = [this] { addRule(); }}
		);
		actions.addChild<sitka::Button>({.label = "Add All", .onPress = [this] { addAll(); }});

		// The selected item's rules.
		rulesColumn = columns.addChild<sitka::Component>(
			{.id = "storage_rules",
			 .size = {kRightColumnWidth, sitka::kAuto},
			 .layout = stack,
			 .overflow = sitka::Overflow::Scroll,
			 .pointerEvents = sitka::PointerEvents::Auto} // for the wheel between what is in it
		);
		rulesHeader = rulesColumn.addChild<sitka::Text>({.style = heading(theme), .text = "RULES"});
		rulesStatus = rulesColumn.addChild<sitka::Text>({.style = body(theme, tokens::color::textDim), .text = "Select an item"});
		ruleList = rulesColumn.addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 2.0F}}
		);
	}

	void StorageConfigDialog::update(ecs::World& newWorld, const assets::AssetRegistry& newRegistry) {
		if (!isOpen()) {
			return;
		}
		world = &newWorld;
		registry = &newRegistry;
		const StorageConfigDialogModel::UpdateType change = model.refresh(newWorld, newRegistry);
		// Its owner is read from the world, and can change while it is open.
		if (model.containerName() != titledName) {
			titledName = model.containerName();
			dialog.get()->setTitle(titledName);
		}
		showHead(newWorld);

		// A toast once per (container, item) whose specific-item rule is short of its minimum and just lost its
		// source, or waits on a tool; the model de-dupes.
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
			for (std::size_t i = 0; i < model.categoryGroups().size(); ++i) {
				expandedCategories.push_back(static_cast<int>(i));
			}
			showItems();
			showForm(model.selectedItemData());
			showRules();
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
		using UpdateType = StorageConfigDialogModel::UpdateType;
		const bool rulesMoved = change == UpdateType::Rules || change == UpdateType::Full || stale;
		if (rulesMoved || change == UpdateType::Inventory) {
			showItems();
		}
		if (change == UpdateType::Full) {
			showForm(model.selectedItemData());
		}
		if (rulesMoved || change == UpdateType::Selection) {
			showRules();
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

	// Every category is open, so the list is at its longest. The form shows once an item is chosen, so the first item's
	// is measured too, and every item's is as tall.
	void StorageConfigDialog::sizeToContent() {
		DialogSize size(*dialog.get());
		const auto measure = [&] { size.measure({itemList.get(), formColumn.get(), rulesColumn.get()}); };
		measure();
		if (!model.availableItems().empty()) {
			showForm(&model.availableItems().front());
			measure();
			showForm(model.selectedItemData());
		}
		showTab(kContentsTab);
		contentsTab.get()->setMinSize({kConfigurationWidth, sitka::kAuto}); // the width its rows wrap in, once the dialog has it
		size.measure({contentsTab.get()->scroller()});
		contentsTab.get()->setMinSize({});
		size.hold();
		sized = true;
	}

	void StorageConfigDialog::showItems() {
		sitka::Component* list = itemList.get();
		if (list == nullptr) {
			return;
		}
		const auto&			  groups = model.categoryGroups();
		const auto&			  items = model.availableItems();
		std::vector<ItemLine> lines;
		for (std::size_t group = 0; group < groups.size(); ++group) {
			const int  index = static_cast<int>(group);
			const bool expanded = std::ranges::find(expandedCategories, index) != expandedCategories.end();
			lines.push_back({
				.key = "category_" + std::to_string(group),
				.label = (expanded ? "v " : "> ") + groups[group].label,
				.category = index,
			});
			if (!expanded) {
				continue;
			}
			for (const std::size_t itemIndex : groups[group].itemIndices) {
				const AvailableItem& item = items[itemIndex];
				std::string			 count = std::to_string(item.currentCount) + "/";
				if (!item.hasRules) {
					count += "0";
				} else {
					count += item.requestedCount == 0 ? "~" : std::to_string(item.requestedCount);
				}
				lines.push_back({
					.key = "item_" + item.defName,
					.label = item.label,
					.trailing = count,
					.selected = item.defName == model.selectedItemDefName(),
					.dim = !item.hasRules,
					.indent = kIndentWidth,
					.defName = item.defName,
				});
				for (const OwnedItem& owned : model.ownedItems()) {
					if (owned.defName == item.defName) {
						lines.push_back({.key = "owned_" + owned.defName + "_" + owned.name.kind + "_" + owned.name.owner, .owned = owned});
					}
				}
			}
		}
		const auto pressed = [this](const ItemLine& line) -> std::function<void()> {
			if (line.category >= 0) {
				return [this, category = line.category] {
					toggleCategory(category);
				};
			}
			return [this, defName = line.defName] {
				selectItem(defName);
			};
		};
		list->reconcileChildren(
			lines,
			[](const ItemLine& line) { return line.key; },
			[&](const ItemLine& line) -> sitka::Ref<sitka::Component> {
				if (line.owned.has_value()) {
					sitka::Ref<OwnedRow> row = list->addChild<OwnedRow>({.id = "storage_" + line.key});
					row.get()->show(*line.owned);
					return row;
				}
				return list->addChild<sitka::ListRow>({
					.id = "storage_" + line.key,
					.label = line.label,
					.trailing = line.trailing,
					.selected = line.selected,
					.dim = line.dim,
					.indent = line.indent,
					.onPress = pressed(line),
				});
			},
			[](sitka::Component& child, const ItemLine& line) {
				if (line.owned.has_value()) {
					static_cast<OwnedRow&>(child).show(*line.owned);
					return;
				}
				auto& row = static_cast<sitka::ListRow&>(child);
				row.setLabel(line.label);
				row.setTrailing(line.trailing);
				row.setSelected(line.selected);
				row.setDim(line.dim);
			}
		);
	}

	void StorageConfigDialog::showForm(const AvailableItem* item) {
		if (form.get() == nullptr) {
			return;
		}
		noSelection.get()->setVisible(item == nullptr);
		form.get()->setVisible(item != nullptr);
		if (item == nullptr) {
			return;
		}
		itemName.get()->setText(item->label);
		priority.get()->setValue(priorityValue(model.pendingRulePriority()));
		minAmount.get()->setText(std::to_string(model.pendingRuleMinAmount()));
		maxAmount.get()->setText(std::to_string(model.pendingRuleMaxAmount()));
		maxAmount.get()->setEnabled(!model.pendingRuleUnlimited());
		unlimited.get()->setChecked(model.pendingRuleUnlimited());
	}

	void StorageConfigDialog::showRules() {
		sitka::Component* list = ruleList.get();
		if (list == nullptr) {
			return;
		}
		const AvailableItem*			item = model.selectedItemData();
		const std::vector<DisplayRule>	none;
		const std::vector<DisplayRule>& rules = item != nullptr ? model.rulesForSelectedItem() : none;
		rulesHeader.get()->setText(item != nullptr ? item->label + " RULES" : std::string("RULES"));
		rulesStatus.get()->setVisible(rules.empty());
		list->setVisible(!rules.empty());
		rulesStatus.get()->setText(item != nullptr ? "No rules configured" : "Select an item");
		list->reconcileChildren(
			rules,
			[](const DisplayRule& rule) { return std::to_string(rule.ruleIndex); },
			[&](const DisplayRule& rule) -> sitka::Ref<sitka::Component> {
				sitka::Ref<RuleRow> row = list->addChild<RuleRow>({});
				row.get()->setRule(rule, [this, index = rule.ruleIndex] { removeRule(index); });
				return row;
			},
			[this](sitka::Component& child, const DisplayRule& rule) {
				static_cast<RuleRow&>(child).setRule(rule, [this, index = rule.ruleIndex] { removeRule(index); });
			}
		);
	}

	void StorageConfigDialog::toggleCategory(int categoryIndex) {
		if (const auto open = std::ranges::find(expandedCategories, categoryIndex); open != expandedCategories.end()) {
			expandedCategories.erase(open);
		} else {
			expandedCategories.push_back(categoryIndex);
		}
		showItems();
	}

	void StorageConfigDialog::selectItem(const std::string& defName) {
		model.selectItem(defName);
		showItems();
		showForm(model.selectedItemData());
		stale = true;
	}

	void StorageConfigDialog::addRule() {
		if (world != nullptr && model.addRule(*world)) {
			stale = true;
		}
	}

	void StorageConfigDialog::addAll() {
		if (world != nullptr && model.addCategoryWildcard(*world)) {
			stale = true;
		}
	}

	void StorageConfigDialog::removeRule(size_t ruleIndex) {
		if (world != nullptr) {
			model.removeRule(*world, ruleIndex);
			stale = true;
		}
	}

	void StorageConfigDialog::selectAll() {
		if (world != nullptr) {
			model.addAllCategories(*world);
			stale = true;
		}
	}

	void StorageConfigDialog::selectNone() {
		if (world != nullptr) {
			model.removeAllRules(*world);
			stale = true;
		}
	}

} // namespace world_sim
