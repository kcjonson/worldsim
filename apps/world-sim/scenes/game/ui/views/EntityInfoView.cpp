#include "EntityInfoView.h"

#include "scenes/game/ui/components/StorageSummary.h"
#include "scenes/shared/SalalUi.h"

#include <ecs/components/Needs.h>

#include <sitka/Context.h>
#include <sitka/components/Select.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <format>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace world_sim {

	namespace {

		constexpr float kAvatarSize = 52.0F;
		constexpr float kIconButtonSize = 18.0F;
		constexpr float kActionButtonHeight = 26.0F;
		constexpr float kSlotButtonHeight = 28.0F;
		constexpr float kChoiceWidth = 180.0F;
		constexpr float kLogMaxHeight = 240.0F;
		constexpr float kScrollbarReserve = 10.0F;

		/// `title` over a line for each item, or "(empty)" beside it.
		std::string itemLines(std::string title, const std::vector<std::string>& items) {
			if (items.empty()) {
				return title + " (empty)";
			}
			for (const std::string& item : items) {
				title += "\n" + item;
			}
			return title;
		}

		// One row of a generic selection's slots. A TextListSlot is its header row and a row per item; a
		// key always names the same kind, so an update knows the component it gets.
		struct SlotRow {
			enum class Kind : std::uint8_t { Text, Bar, ListHeader, ListItem, Button, Choice, Storage };

			std::string			  key;
			std::string			  id; // a button's
			Kind				  kind = Kind::Text;
			std::string			  text;
			float				  percent = 0.0F;
			std::function<void()> onClick;
			ChoiceSlot			  choice;
			StorageSlot			  storage;
		};

		std::vector<sitka::SelectOption> selectOptions(const std::vector<ChoiceSlot::Option>& options) {
			std::vector<sitka::SelectOption> made;
			made.reserve(options.size());
			for (const ChoiceSlot::Option& option : options) {
				made.push_back({.label = option.label, .value = option.value});
			}
			return made;
		}

		// A choice's label with its Select beside it.
		class ChoiceRow : public sitka::Component {
		  public:
			struct Args {
				UI_COMMON_ARGS
				ChoiceSlot choice;
			};

			explicit ChoiceRow(const Args& args)
				: choice(args.choice) {}

			// Closes the open menu only when what it offers has changed.
			void show(const ChoiceSlot& shown) {
				sitka::Select* field = select.get();
				if (field == nullptr) {
					return;
				}
				if (shown.options != choice.options) {
					field->setOptions(selectOptions(shown.options));
				}
				if (field->getValue() != shown.value) {
					field->setValue(shown.value);
				}
				choice = shown;
			}

			[[nodiscard]] const char* typeName() const override { return "ChoiceRow"; }

		  protected:
			void onMount() override {
				sitka::Component::onMount();
				const sitka::Theme& theme = getContext()->getTheme();
				setLayout({.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space2), .alignItems = sitka::AlignItems::Center});
				addChild<sitka::Text>(
					{.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text}), .text = choice.label + ":"}
				);
				select = addChild<sitka::Select>({
					.size = {kChoiceWidth, sitka::kAuto},
					.options = selectOptions(choice.options),
					.value = choice.value,
					.controlSize = sitka::ControlSize::Sm,
					.onChange = [this](const std::string& chosen) { choice.onChoose(chosen); },
				});
			}

		  private:
			ChoiceSlot				   choice;
			sitka::Ref<sitka::Select> select;
		};

		std::vector<SlotRow> rowsOf(const std::vector<InfoSlot>& slots, std::uint32_t generation) {
			std::vector<SlotRow>							rows;
			std::array<std::size_t, std::variant_size_v<InfoSlot>> ofKind{};
			for (const InfoSlot& each : slots) {
				const std::string key = std::format("{}_{}", generation, ofKind[each.index()]++);
				std::visit(
					[&](const auto& slot) {
						using T = std::decay_t<decltype(slot)>;
						if constexpr (std::is_same_v<T, TextSlot>) {
							rows.push_back({.key = key + "_text", .kind = SlotRow::Kind::Text, .text = slot.label.empty() ? slot.value : slot.label + ": " + slot.value});
						} else if constexpr (std::is_same_v<T, ProgressBarSlot>) {
							rows.push_back({.key = key + "_bar", .kind = SlotRow::Kind::Bar, .text = slot.label, .percent = slot.value});
						} else if constexpr (std::is_same_v<T, TextListSlot>) {
							rows.push_back({.key = key + "_list", .kind = SlotRow::Kind::ListHeader, .text = slot.header + ":"});
							for (std::size_t item = 0; item < slot.items.size(); ++item) {
								rows.push_back(
									{.key = std::format("{}_item_{}", key, item),
									 .kind = SlotRow::Kind::ListItem,
									 .text = "- " + slot.items[item]}
								);
							}
						} else if constexpr (std::is_same_v<T, ActionButtonSlot>) {
							const std::string id = "entity_action_" + slot.role;
							assert(!slot.role.empty() && "an action button's role says what it does");
							assert(std::ranges::find(rows, id, &SlotRow::id) == rows.end() && "a role names one button in a panel");
							// A component's id is fixed, so a button whose role changes in place is another row.
							rows.push_back(
								{.key = std::format("{}_button_{}", generation, slot.role),
								 .id = id,
								 .kind = SlotRow::Kind::Button,
								 .text = slot.label,
								 .onClick = slot.onClick}
							);
						} else if constexpr (std::is_same_v<T, ChoiceSlot>) {
							rows.push_back({.key = std::format("{}_choice_{}", generation, slot.label), .kind = SlotRow::Kind::Choice, .choice = slot});
						} else if constexpr (std::is_same_v<T, StorageSlot>) {
							rows.push_back({.key = key + "_storage", .kind = SlotRow::Kind::Storage, .storage = slot});
						}
					},
					each
				);
			}
			return rows;
		}

	} // namespace

	EntityInfoView::EntityInfoView(const Args& args)
		: theme::Panel({.variant = theme::PanelVariant::Panel, .accent = theme::PanelAccent::Accent, .flush = true}),
		  modelCallbacks({
			  .onOpenCraftingDialog = args.onOpenCraftingDialog,
			  .onPlace = args.onPlace,
			  .onCancelInstall = args.onCancelInstall,
			  .onMoveFurniture = args.onMoveFurniture,
			  .onOpenStorageConfig = args.onOpenStorageConfig,
			  .queryResources = args.queryResources,
			  .onDemolishFoundation = args.onDemolishFoundation,
			  .onDemolishBuilding = args.onDemolishBuilding,
			  .onModifyFoundation = args.onModifyFoundation,
			  .onDemolishWallSegment = args.onDemolishWallSegment,
			  .onDemolishOpening = args.onDemolishOpening,
			  .onCancelRemoval = args.onCancelRemoval,
			  .markOrders = args.markOrders,
			  .onOwnerChosen = args.onOwnerChosen,
			  .onWearerChosen = args.onWearerChosen,
			  .onCommunalChosen = args.onCommunalChosen,
		  }),
		  onClose(args.onClose),
		  onDetails(args.onDetails),
		  onToggleControl(args.onToggleControl),
		  onGoTo(args.onGoTo),
		  onPriorities(args.onPriorities) {}

	void EntityInfoView::onMount() {
		if (getSizeSpec().width.isAuto()) {
			setSize({kWidth, getSizeSpec().height});
		}
		theme::Panel::onMount();
		// Nothing is selected until the model says otherwise.
		setVisible(false);

		const sitka::Theme& theme = getContext()->getTheme();
		const float		 gap = theme.get(tokens::spacing::space2);
		const float		 tight = theme.get(tokens::spacing::space1);
		const sitka::Style	 bodyText = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text});
		const sitka::Style	 dimText = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim});

		const auto column = [](float spacing) {
			return sitka::Layout{.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = spacing};
		};

		sitka::Ref<sitka::Component> root = body().addChild<sitka::Component>({
			.id = "entity_info_root",
			.size = {sitka::percent(100.0F), sitka::kAuto},
			.layout = {
				.display = sitka::Display::Flex,
				.flexDirection = sitka::FlexDirection::Column,
				.gap = gap,
				.padding = theme.get(tokens::spacing::space3)
			},
		});

		// The header: avatar, identity column, the eye and close buttons.
		sitka::Ref<sitka::Component> header = root.addChild<sitka::Component>({
			.id = "entity_info_header",
			.layout = {.display = sitka::Display::Flex, .gap = gap, .alignItems = sitka::AlignItems::Start},
		});
		avatarSlot = header.addChild<sitka::Component>({.id = "entity_info_avatar", .size = {kAvatarSize, kAvatarSize}});
		sitka::Layout identityLayout = column(tight);
		identityLayout.flexGrow = 1.0F;
		sitka::Ref<sitka::Component> identity =
			header.addChild<sitka::Component>({.id = "entity_info_identity", .size = {0.0F, sitka::kAuto}, .layout = identityLayout});
		nameText = identity.addChild<sitka::Text>(
			{.id = "entity_info_name",
			 .style = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::textBright}),
			 .wrap = true}
		);
		subtitleText = identity.addChild<sitka::Text>({
			.id = "entity_info_subtitle",
			.visible = false,
			.style = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textDim}),
			.wrap = true,
		});
		moodBar = identity.addChild<sitka::ProgressBar>({
			.id = "entity_info_mood",
			.value = 1.0F,
			.tone = sitka::Tone::Auto,
			.label = "Mood",
			.controlSize = sitka::ControlSize::Sm,
			.inlineLabel = true,
		});
		// Its own line, wrapping: a cause's name can be any length, which the bar's inline text cannot hold.
		moodCauseText = identity.addChild<sitka::Text>({.id = "entity_info_mood_cause", .visible = false, .style = dimText, .wrap = true});
		// The current task over a thin bar: a task's name can be any length, so it wraps here where the
		// inline label the mood bar uses couldn't.
		taskRow = identity.addChild<sitka::Component>({.id = "entity_info_task", .layout = column(tight)});
		sitka::Ref<sitka::Component> taskHead =
			taskRow.addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = gap, .alignItems = sitka::AlignItems::Start}});
		taskText = taskHead.addChild<sitka::Text>(
			{.id = "entity_info_task_name", .layout = {.flexGrow = 1.0F}, .style = dimText, .wrap = true}
		);
		taskPercent = taskHead.addChild<sitka::Text>({
			.id = "entity_info_task_percent",
			.layout = {.flexShrink = 0.0F},
			.style = world_sim::text(
				theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fsSm, .color = tokens::color::accent}
			),
		});
		taskBar = taskRow.addChild<sitka::ProgressBar>({.value = 0.0F, .tone = sitka::Tone::Accent, .controlSize = sitka::ControlSize::Sm});
		sitka::Ref<sitka::Component> buttons = header.addChild<sitka::Component>({
			.id = "entity_info_buttons",
			.layout = {.display = sitka::Display::Flex, .gap = tight, .flexShrink = 0.0F},
		});

		// Small inset squares; the state layers give them their hover.
		const sitka::Style glyph{
			.backgroundColor = theme.get(tokens::color::bgInset),
			.borderColor = theme.get(tokens::color::lineEdge),
			.borderWidth = theme.get(tokens::border::bw),
			.borderRadius = theme.get(tokens::radius::rSm),
			.color = theme.get(tokens::color::textDim),
		};
		const auto glyphButton = [&](const char* id, const char* icon, std::function<void()> press) {
			return buttons.addChild<sitka::Button>({
				.id = id,
				.size = {kIconButtonSize, kIconButtonSize},
				.style = glyph,
				.icon = icon,
				.controlSize = sitka::ControlSize::Sm,
				.onPress = std::move(press),
			});
		};
		eyeButton = glyphButton("entity_info_details", "eye", [this]() {
			if (onDetails) {
				onDetails();
			}
		});
		glyphButton("entity_info_close", "close", [this]() {
			if (onClose) {
				onClose();
			}
		});

		tabBar = root.addChild<sitka::TabBar>({
			.id = "entity_info_tabs",
			.tabs =
				{{.id = "needs", .label = "Needs"},
				 {.id = "bio", .label = "Bio"},
				 {.id = "gear", .label = "Gear"},
				 {.id = "log", .label = "Log"}},
			.selectedId = "needs",
			.onSelect = [this](const std::string& tabId) { setActiveTab(tabId); },
		});

		// Needs: a bar for each slot a creature's need list can hold, labelled and shown for the needs it has.
		needsBody = root.addChild<sitka::Component>({.id = "entity_info_needs", .layout = column(tight)});
		needBars.clear();
		for (std::size_t slot = 0; slot < ecs::kNeedCapacity; ++slot) {
			needBars.push_back(needsBody.addChild<NeedBar>({.id = "entity_info_need_" + std::to_string(slot)}));
		}

		bioBody = root.addChild<sitka::Component>({.id = "entity_info_bio", .visible = false, .layout = column(tight)});
		bioAge = bioBody.addChild<sitka::Text>({.id = "entity_info_bio_age", .style = bodyText, .wrap = true});
		bioMood = bioBody.addChild<sitka::Text>({.id = "entity_info_bio_mood", .style = bodyText, .wrap = true});

		// Gear: what's in hand, the belt's tools, the carry meter, the backpack.
		gearBody = root.addChild<sitka::Component>(
			{.id = "entity_info_gear", .visible = false, .layout = column(theme.get(tokens::spacing::space15))}
		);
		gearHands =
			gearBody.addChild<sitka::Text>({.id = "entity_info_gear_hands", .style = bodyText, .text = "Armed: (empty)", .wrap = true});
		gearBelt = gearBody.addChild<sitka::Text>({.id = "entity_info_gear_belt", .style = dimText, .text = "Belt: (empty)", .wrap = true});
		carryBar = gearBody.addChild<sitka::ProgressBar>({
			.id = "entity_info_carry",
			.value = 0.0F,
			.tone = sitka::Tone::Info,
			.label = "Carry",
			.controlSize = sitka::ControlSize::Sm,
			.inlineLabel = true,
		});
		gearPack =
			gearBody.addChild<sitka::Text>({.id = "entity_info_gear_pack", .style = dimText, .text = "Backpack: (empty)", .wrap = true});

		// Log: the colonist's thoughts, newest first, scrolling past kLogMaxHeight.
		logBody = root.addChild<sitka::Component>({
			.id = "entity_info_log",
			.visible = false,
			.maxSize = {sitka::kAuto, kLogMaxHeight},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {0.0F, kScrollbarReserve, 0.0F, 0.0F}},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
		logList = logBody.addChild<ThoughtLogList>({
			.id = "entity_info_log_list",
			.onFilter = [this](ThoughtLogFilter filter) { thoughtLog.setFilter(filter); },
			.onShowOlder = [this] { thoughtLog.showOlder(); },
		});

		actionRow = root.addChild<sitka::Component>({.id = "entity_info_actions", .layout = {.display = sitka::Display::Flex, .gap = gap}});
		const auto actionButton = [&](const char* id, const char* label, std::function<void()> press) {
			return actionRow.addChild<sitka::Button>({
				.id = id,
				.size = {sitka::kAuto, kActionButtonHeight},
				.layout = {.flexGrow = 1.0F},
				.label = label,
				.variant = sitka::ButtonVariant::Secondary,
				.onPress = std::move(press),
			});
		};
		draftButton = actionButton("entity_info_draft", "Draft", [this]() {
			if (onToggleControl && selectedColonistId != ecs::EntityID{0}) {
				onToggleControl(selectedColonistId);
			}
		});
		actionButton("entity_info_goto", "Go to", [this]() {
			if (onGoTo && selectedColonistId != ecs::EntityID{0}) {
				onGoTo(selectedColonistId);
			}
		});
		actionButton("entity_info_priorities", "Priorities", [this]() {
			if (onPriorities && selectedColonistId != ecs::EntityID{0}) {
				onPriorities(selectedColonistId);
			}
		});

		slotsBody = root.addChild<sitka::Component>({.id = "entity_info_slots", .visible = false, .layout = column(gap)});
	}

	void EntityInfoView::update(
		ecs::World&							   world,
		const assets::AssetRegistry&		   assetRegistry,
		const assets::RecipeRegistry&		   recipeRegistry,
		const Selection&					   selection,
		const construction::ConstructionWorld* constructionWorld,
		const ecs::RoomDetectionSystem*		   roomDetection
	) {
		const auto updateType = model.refresh(
			selection, world, assetRegistry, recipeRegistry, modelCallbacks, getContext()->getClock().now(), constructionWorld, roomDetection
		);
		switch (updateType) {
			case EntityInfoModel::UpdateType::None:
				break;
			case EntityInfoModel::UpdateType::Hide:
				setVisible(false);
				break;
			case EntityInfoModel::UpdateType::Show:
				setVisible(true);
				applyContent(model.content(), true);
				break;
			case EntityInfoModel::UpdateType::Structure:
				applyContent(model.content(), true);
				break;
			case EntityInfoModel::UpdateType::Values:
				applyContent(model.content(), false);
				break;
		}
		if (const auto* colonist = std::get_if<ColonistSelection>(&selection); colonist != nullptr) {
			thoughtLog.select(colonist->entityId);
			// The log is built only while its tab is the one shown.
			if (logBody.get()->isVisible() && world.isAlive(colonist->entityId)) {
				thoughtLog.refresh(world, colonist->entityId);
				logList.get()->show(thoughtLog);
			}
		}
	}

	void EntityInfoView::applyContent(const PanelContent& content, bool structural) {
		if (nameText.get() == nullptr) {
			return;
		}
		if (content.colonist.has_value()) {
			nameText.get()->setText(content.colonist->name);
			applyColonist(*content.colonist, structural);
		} else {
			nameText.get()->setText(content.title);
			applyGeneric(content, structural);
		}
	}

	void EntityInfoView::applyColonist(const ColonistPanelData& data, bool structural) {
		selectedColonistId = data.id;

		avatarSlot.get()->setVisible(true);
		showAvatar(data.name, data.moodValue / 100.0F);
		subtitleText.get()->setVisible(false);
		moodBar.get()->setVisible(true);
		taskRow.get()->setVisible(true);
		eyeButton.get()->setVisible(static_cast<bool>(onDetails));
		tabBar.get()->setVisible(true);
		actionRow.get()->setVisible(true);
		slotsBody.get()->setVisible(false);

		sitka::ProgressBar& mood = *moodBar.get();
		mood.setValue(data.moodValue / 100.0F);
		mood.setValueText(std::format("{}% {}", static_cast<int>(data.moodValue), data.moodLabel));
		// The player can always see what pulls his mood down.
		moodCauseText.get()->setVisible(!data.moodCause.empty());
		moodCauseText.get()->setText("Mood cause: " + data.moodCause);

		const bool acting = data.taskProgress >= 0.0F;
		taskText.get()->setText(data.currentTask);
		taskPercent.get()->setVisible(acting);
		if (acting) {
			taskPercent.get()->setText(std::format("{}%", static_cast<int>(data.taskProgress * 100.0F)));
		}
		taskBar.get()->setValue(acting ? data.taskProgress : 0.0F);

		for (std::size_t i = 0; i < needBars.size(); ++i) {
			NeedBar*   bar = needBars[i].get();
			const bool has = i < data.needs.size();
			bar->setVisible(has);
			if (has) {
				bar->setLabel(data.needs[i].label);
				bar->setPercent(data.needs[i].value);
			}
		}

		bioAge.get()->setText("Age: " + data.age);
		bioMood.get()->setText(std::format("Mood: {}% {}", static_cast<int>(data.moodValue), data.moodLabel));

		gearHands.get()->setText("Armed: " + data.hands);
		gearBelt.get()->setText(itemLines("Belt:", data.belt));

		const float ratio = data.capacityKg > 0.0F ? data.carriedKg / data.capacityKg : 0.0F;
		carryBar.get()->setValue(ratio);
		carryBar.get()->setValueText(
			std::format("{:.1f} / {:.0f} kg", data.carriedKg, data.capacityKg)
		);

		gearPack.get()->setText(itemLines("Backpack:", data.backpack));

		draftButton.get()->setLabel(data.controlled ? "Release" : "Draft");

		if (structural) {
			tabBar.get()->setSelectedId("needs");
			setActiveTab("needs");
			logBody.get()->scrollTo({0.0F, 0.0F});
		}
	}

	void EntityInfoView::applyGeneric(const PanelContent& content, bool structural) {
		selectedColonistId = ecs::EntityID{0};

		avatarSlot.get()->setVisible(false);
		moodBar.get()->setVisible(false);
		moodCauseText.get()->setVisible(false);
		taskRow.get()->setVisible(false);
		eyeButton.get()->setVisible(false);
		tabBar.get()->setVisible(false);
		needsBody.get()->setVisible(false);
		bioBody.get()->setVisible(false);
		gearBody.get()->setVisible(false);
		logBody.get()->setVisible(false);
		actionRow.get()->setVisible(false);
		slotsBody.get()->setVisible(!content.slots.empty());

		subtitleText.get()->setText(content.subtitle);
		subtitleText.get()->setVisible(!content.subtitle.empty());

		if (structural) {
			++slotGeneration;
		}
		showSlots(content.slots);
	}

	// Keyed by the slot's place among those of its kind and the selection's generation: a values update keeps every row but
	// those that came or went, whatever else moves up or down, and a new selection builds them all.
	void EntityInfoView::showSlots(const std::vector<InfoSlot>& slots) {
		sitka::Component* column = slotsBody.get();
		if (column == nullptr) {
			return;
		}
		const sitka::Theme& theme = getContext()->getTheme();
		column->reconcileChildren(
			rowsOf(slots, slotGeneration),
			[](const SlotRow& row) { return row.key; },
			[&](const SlotRow& row) -> sitka::Ref<sitka::Component> {
				switch (row.kind) {
					case SlotRow::Kind::Bar:
						return column->addChild<NeedBar>({.label = row.text, .percent = row.percent});
					case SlotRow::Kind::Button:
						return column->addChild<sitka::Button>({
							.id = row.id,
							.size = {sitka::percent(100.0F), kSlotButtonHeight},
							.label = row.text,
							.variant = sitka::ButtonVariant::Secondary,
							.onPress = row.onClick,
						});
					case SlotRow::Kind::Choice:
						return column->addChild<ChoiceRow>({.choice = row.choice});
					case SlotRow::Kind::Storage:
						return column->addChild<StorageSummary>({.storage = row.storage});
					case SlotRow::Kind::ListHeader:
						return column->addChild<sitka::Text>(
							{.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim}),
							 .text = row.text,
							 .wrap = true}
						);
					case SlotRow::Kind::Text:
					case SlotRow::Kind::ListItem:
						break;
				}
				return column->addChild<sitka::Text>(
					{.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text}),
					 .text = row.text,
					 .wrap = true}
				);
			},
			[](sitka::Component& shown, const SlotRow& row) {
				switch (row.kind) {
					case SlotRow::Kind::Bar: {
						auto& bar = static_cast<NeedBar&>(shown);
						bar.setLabel(row.text);
						bar.setPercent(row.percent);
						return;
					}
					case SlotRow::Kind::Button: {
						auto& button = static_cast<sitka::Button&>(shown);
						button.setLabel(row.text);
						button.setOnPress(row.onClick);
						return;
					}
					case SlotRow::Kind::Choice:
						static_cast<ChoiceRow&>(shown).show(row.choice);
						return;
					case SlotRow::Kind::Storage:
						static_cast<StorageSummary&>(shown).show(row.storage);
						return;
					case SlotRow::Kind::Text:
					case SlotRow::Kind::ListHeader:
					case SlotRow::Kind::ListItem:
						break;
				}
				static_cast<sitka::Text&>(shown).setText(row.text);
			}
		);
	}

	// theme::Avatar takes its seed once, so another colonist gets a new one.
	void EntityInfoView::showAvatar(const std::string& seed, float mood) {
		if (theme::Avatar* shown = avatar.get(); shown != nullptr && seed == avatarSeed) {
			shown->setMood(mood);
			return;
		}
		if (avatar.get() != nullptr) {
			avatarSlot.get()->removeChild(avatar);
		}
		avatarSeed = seed;
		avatar = avatarSlot.addChild<theme::Avatar>({.size = {kAvatarSize, kAvatarSize}, .seed = seed, .mood = mood});
	}

	void EntityInfoView::setActiveTab(const std::string& tabId) {
		needsBody.get()->setVisible(tabId == "needs");
		bioBody.get()->setVisible(tabId == "bio");
		gearBody.get()->setVisible(tabId == "gear");
		logBody.get()->setVisible(tabId == "log");
	}

} // namespace world_sim
