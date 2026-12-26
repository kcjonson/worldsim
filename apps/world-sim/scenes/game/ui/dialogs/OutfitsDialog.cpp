#include "OutfitsDialog.h"

#include "DialogSize.h"

#include "scenes/game/ui/clothing/OutfitNames.h"
#include "scenes/game/ui/components/CutText.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Button.h>
#include <sitka/components/ListRow.h>
#include <sitka/components/Tooltip.h>
#include <sitka/theme/Tokens.h>
#include <sitka/theme/Variants.h>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float kWidth = 960.0F;
		constexpr float kGap = 12.0F;
		constexpr float kListWidth = 180.0F;
		constexpr float kScrollbarRoom = 10.0F;
		constexpr float kRowPad = 16.0F; // sitka::ListRow's, both sides
		constexpr float kNameWidth = 260.0F;
		constexpr float kSidebarWidth = 228.0F;

		std::string idOf(outfits::OutfitId id) {
			return "outfit_" + std::to_string(static_cast<std::uint32_t>(id));
		}

		float controlHeight(const sitka::Theme& theme) {
			return sitka::sizeMetrics(theme, sitka::ControlSize::Sm).controlHeight;
		}

	} // namespace

	OutfitsDialog::OutfitsDialog(const Args& args)
		: onClose(args.onClose) {}

	void OutfitsDialog::open(sitka::Component& opener, int newPlayer) {
		if (isOpen()) {
			return;
		}
		player = newPlayer;
		sized = false;
		toName = false;
		nameStale = true;
		dialog = sitka::Dialog::open(
			opener,
			{
				.id = "outfits",
				.title = "Outfits",
				.panelSize = {kWidth, sitka::kAuto},
				.onClose =
					[this] {
						closed();
						if (onClose) {
							onClose();
						}
					},
			},
			player
		);
		if (sitka::Dialog* shown = dialog.get()) {
			build(*shown);
		}
	}

	void OutfitsDialog::close() {
		if (sitka::Dialog* shown = dialog.get()) {
			sitka::Context&					context = *shown->getContext();
			const sitka::Ref<sitka::Dialog> entry = dialog;
			closed();
			context.closeOverlay(entry);
		}
	}

	// Everything it built lives under the dialog and reads null from here.
	void OutfitsDialog::closed() {
		takeName();
		dialog = {};
	}

	void OutfitsDialog::build(sitka::Dialog& shown) {
		const auto columns = shown.content().addChild<sitka::Component>({
			.id = "outfits_columns",
			.layout = {.display = sitka::Display::Flex, .gap = kGap, .flexGrow = 1.0F},
		});
		addList(columns);
		columns.addChild<sitka::Rectangle>(
			{.size = {1.0F, sitka::kAuto},
			 .layout = {.flexShrink = 0.0F},
			 .style = {.backgroundColor = shown.getContext()->getTheme().get(tokens::color::lineEdge)}}
		);
		addOutfit(columns);
	}

	void OutfitsDialog::addList(const sitka::Ref<sitka::Component>& columns) {
		const sitka::Theme& theme = columns.get()->getContext()->getTheme();
		const float			ring = focusRingReach(theme);
		list = columns.addChild<sitka::Component>({
			.id = "outfits_list",
			.size = {kListWidth, sitka::kAuto},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kGap, .flexShrink = 0.0F},
		});
		rows = list.addChild<sitka::Component>({
			.id = "outfits_rows",
			.size = {sitka::kAuto, 0.0F}, // for its content to be measured
			// With New outfit under it, as tall as the open outfit beside it.
			.minSize = {sitka::kAuto, ClothingSlotBoxes::kHeight + (2.0F * ring)},
			.margin = -ring, // the clip leaves the focus rings their room
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {ring, kScrollbarRoom, ring, ring}},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between the rows
			.focusGroup = sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Vertical},
		});
		rowProbe = list.addChild<sitka::Text>({.visible = false, .style = sitka::styles::text::body}); // a row's
		noRows = list.addChild<sitka::Text>({
			.id = "outfits_none",
			.visible = false,
			.style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::textDim}),
			.text = "No outfits",
		});
		list.addChild<sitka::Button>({
			.id = "outfit_new",
			.layout = {.flexShrink = 0.0F, .alignSelf = sitka::AlignItems::Start},
			.label = "New outfit",
			.icon = "plus",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { makeAndName(&OutfitsModel::makeNew); },
		});
	}

	void OutfitsDialog::addOutfit(const sitka::Ref<sitka::Component>& columns) {
		pane = columns.addChild<sitka::Component>({
			.id = "outfit_open",
			.size = {0.0F, sitka::kAuto},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kGap, .flexGrow = 1.0F},
		});
		const auto top = pane.addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .justifyContent = sitka::JustifyContent::SpaceBetween, .flexShrink = 0.0F}}
		);
		nameBox = top.addChild<sitka::Component>(
			{.size = {kNameWidth, controlHeight(columns.get()->getContext()->getTheme())}, .layout = {.flexShrink = 0.0F}}
		);
		const auto buttons = top.addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = kGap}});
		buttons.addChild<sitka::Button>({
			.id = "outfit_copy",
			.label = "Copy",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { makeAndName(&OutfitsModel::copy); },
		});
		buttons.addChild<sitka::Button>({
			.id = "outfit_delete",
			.label = "Delete",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { model.remove(); },
		});

		const auto middle = pane.addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = kGap, .flexShrink = 0.0F}});
		slots = middle.addChild<ClothingSlotBoxes>({
			.id = "outfit_slots",
			.size = {0.0F, sitka::kAuto},
			.layout = {.flexGrow = 1.0F},
			.onSelect = [this](assets::ClothingSlot slot) { model.select(slot); },
		});
		dummy = slots.get()->middle().addChild<ClothingFigure>({.id = "outfit_dummy"});
		sidebar = middle.addChild<ClothingSlotSidebar>({
			.id = "outfit_sidebar",
			.size = {kSidebarWidth, ClothingSlotBoxes::kHeight},
			.onTick = [this](const std::optional<outfits::TypePath>& at, bool ticked) { model.tick(at, ticked); },
		});
	}

	void OutfitsDialog::update(ecs::World& world) {
		// A pressed row stays where it is until its release: the press may have just taken a name, which re-sorts the list.
		if (!isOpen() || rows.get()->isPressed()) {
			return;
		}
		if (model.refresh(world) || !sized || nameStale) {
			showList();
			showOutfit();
		}
		if (!sized) {
			sizeToContent();
		}
	}

	// With an open outfit's room in it, for the first one that is made.
	void OutfitsDialog::sizeToContent() {
		sized = true;
		pane.get()->setVisible(true);
		DialogSize size(*dialog.get());
		size.measure({rows.get()});
		size.hold();
		// From here the rows are as tall as they need, up to what the panel leaves them, with New outfit right under.
		list.get()->parent().get()->setSize({sitka::kAuto, 0.0F});
		rows.get()->setSize({});
		rows.get()->setMinSize({});
		showList();
		pane.get()->setVisible(model.opened().has_value());
	}

	void OutfitsDialog::showList() {
		const auto isOpenOne = [this](const OutfitsModel::Row& row) {
			return row.id == model.opened()->id;
		};
		rows.get()->reconcileChildren(
			model.rows(),
			[](const OutfitsModel::Row& row) { return idOf(row.id) + row.name; }, // its label is cut as it is made
			[&](const OutfitsModel::Row& row) {
				cutToFit(*rowProbe.get(), row.name, kListWidth - kScrollbarRoom - kRowPad);
				const std::string label = rowProbe.get()->getText();
				const auto		  made = rows.addChild<sitka::ListRow>({
						   .id = idOf(row.id),
						   .layout = {.flexShrink = 0.0F},
						   .label = label,
						   .selected = isOpenOne(row),
						   .onPress = [this, id = row.id] {
						   takeName();
						   model.open(id);
					   },
				   });
				if (label != row.name) {
					made.get()->setTooltip(sitka::tooltip({.description = row.name}));
				}
				return made;
			},
			[&](sitka::Component& made, const OutfitsModel::Row& row) { static_cast<sitka::ListRow&>(made).setSelected(isOpenOne(row)); }
		);
		// The size is worked out with the rows' room and not the words'.
		noRows.get()->setVisible(model.rows().empty() && sized);
		rows.get()->setVisible(!model.rows().empty() || !sized);
	}

	void OutfitsDialog::showOutfit() {
		const std::optional<OutfitsModel::Open>& outfit = model.opened();
		pane.get()->setVisible(outfit.has_value());
		if (!outfit.has_value()) {
			if (name.get() != nullptr) {
				nameBox.get()->removeChild(name);
			}
			named = {};
			nameStale = false;
			return;
		}
		slots.get()->show(outfit->slots, outfit->selected);
		dummy.get()->show(outfit->dummy);
		sidebar.get()->show(outfit->sidebar);
		showName(*outfit);
	}

	// A field is made for each name, since what stands in it while it is empty can't be changed: the name the outfit has.
	void OutfitsDialog::showName(const OutfitsModel::Open& outfit) {
		const OutfitsModel::Row shown{.id = outfit.id, .name = outfit.name};
		if (!std::exchange(nameStale, false) && shown == named) {
			return;
		}
		const sitka::TextInput* old = name.get();
		const bool				isFocused = toName || (old != nullptr && old->isFocusedBy(player) && shown.id == named.id);
		const bool				isMoved = !(shown == named);
		named = shown;
		if (old != nullptr) {
			nameBox.get()->removeChild(name);
		}
		nameBefore = toName ? std::string{} : outfit.name;
		toName = false;
		name = nameBox.addChild<sitka::TextInput>({
			.id = "outfit_name",
			.size = {kNameWidth, controlHeight(nameBox.get()->getContext()->getTheme())},
			.onBlur =
				[this](sitka::Component& /*field*/) {
					takeName();
					nameStale = true;
				},
			.text = nameBefore,
			.placeholder = outfit.name,
			.maxLength = std::max(kLongestOutfitName, outfit.name.size()),
			.onChange =
				[this](const std::string& typed) {
					const bool isRefused = !outfitName(typed).empty() && !model.canRename(typed);
					name.get()->setStyle(
						isRefused ? sitka::Style{.borderColor = name.get()->getContext()->getTheme().get(tokens::color::statusCrit)}
								  : sitka::Style{}
					);
				},
			.onSubmit = [this](const std::string& /*typed*/) { takeName(); },
		});
		if (isFocused) {
			name.get()->focus(player);
		}
		if (isMoved) {
			sitka::Component& scroller = *rows.get();
			scroller.getContext()->layout();
			for (const sitka::ComponentId child : scroller.getChildren()) {
				if (const sitka::Component* row = scroller.getContext()->find(child); row->getId() == idOf(outfit.id)) {
					const cedar::Rect box = row->getBounds();
					scroller.scrollTo({0.0F, std::min(box.y, std::max(scroller.getScroll().y, box.y + box.height - scroller.getSize().y))});
				}
			}
		}
	}

	void OutfitsDialog::takeName() {
		if (const sitka::TextInput* field = name.get(); field != nullptr && field->getText() != nameBefore) {
			nameBefore = field->getText();
			model.rename(field->getText());
			nameStale = true;
		}
	}

	void OutfitsDialog::makeAndName(void (OutfitsModel::*make)()) {
		takeName();
		(model.*make)();
		toName = true;
	}

} // namespace world_sim
