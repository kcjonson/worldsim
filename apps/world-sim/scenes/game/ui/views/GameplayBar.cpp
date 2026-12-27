#include "GameplayBar.h"

#include "scenes/shared/SalalUi.h"

#include <world/rendering/WallView.h>

#include <sitka/Context.h>

namespace world_sim {

	namespace {

		constexpr float kButtonHeight = 36.0F;
		constexpr float kButtonSpacing = 8.0F;
		constexpr float kHorizontalPadding = 12.0F;

		sitka::MenuItem
		item(std::string id, std::string label, const std::function<void(const std::string&)>& callback, std::string value) {
			return {
				.id = std::move(id),
				.label = std::move(label),
				.onSelect = [callback, value = std::move(value)]() { callback(value); },
				.enabled = static_cast<bool>(callback),
			};
		}

		const char* wallViewLabel(worldview::WallLook look) {
			switch (look) {
				case worldview::WallLook::ShortWalls:
					return "Short walls";
				case worldview::WallLook::FullHeight:
					return "Full walls";
			}
			return "";
		}

	} // namespace

	GameplayBar::GameplayBar(const Args& args)
		: onOrderSelected(args.onOrderSelected),
		  onProductionSelected(args.onProductionSelected),
		  onStructureSelected(args.onStructureSelected),
		  onWork(args.onWork),
		  onConditions(args.onConditions),
		  onOutfits(args.onOutfits),
		  onRoomsToggle(args.onRoomsToggle),
		  onWallViewStep(args.onWallViewStep),
		  wallLook(worldview::WallLook::ShortWalls) {}

	void GameplayBar::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		if (getSizeSpec().height.isAuto()) {
			setSize({getSizeSpec().width, kHeight});
		}
		sitka::Layout row = getLayout();
		row.display = sitka::Display::Flex;
		row.flexDirection = sitka::FlexDirection::Row;
		row.gap = kButtonSpacing;
		row.padding = {0.0F, kHorizontalPadding};
		row.alignItems = sitka::AlignItems::Center;
		setLayout(row);
		setStyle(
			sitka::Style{
				.backgroundColor = theme.get(tokens::color::bgPanel),
				.borderColor = theme.get(tokens::color::lineEdge),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rMd),
			}
				.extend(getDeclaredStyle())
		);

		const auto dropdown = [&](const char* id, const char* label, std::vector<sitka::MenuItem> items) {
			sitka::Ref<sitka::DropdownButton> made = addChild<sitka::DropdownButton>(
				{.id = id, .size = {sitka::kAuto, kButtonHeight}, .label = label, .items = std::move(items), .side = sitka::Side::Above}
			);
			dropdowns.push_back(made);
			return made;
		};
		orders = dropdown("orders_dropdown", "Orders", {});
		dropdown(
			"build_dropdown",
			"Build",
			{item("build_menu_foundation", "Foundation", onStructureSelected, "foundation"),
			 item("build_menu_wall", "Wall", onStructureSelected, "wall"),
			 item("build_menu_door", "Door", onStructureSelected, "door"),
			 item("build_menu_window", "Window", onStructureSelected, "window")}
		);
		production = dropdown("production_dropdown", "Production", {});
		// Placeholders: no zone system exists yet, this holds the slot the zones work will fill.
		dropdown(
			"zones_dropdown",
			"Zones",
			{{.id = "zones_menu_stockpile", .label = "Stockpile", .enabled = false},
			 {.id = "zones_menu_growing", .label = "Growing", .enabled = false},
			 {.id = "zones_menu_dumping", .label = "Dumping", .enabled = false}}
		);

		addChild<sitka::Button>({
			.id = "work_button",
			.enabled = static_cast<bool>(onWork),
			.size = {sitka::kAuto, kButtonHeight},
			.label = "Work",
			.variant = sitka::ButtonVariant::Secondary,
			.onPress = onWork,
		});
		addChild<sitka::Button>({
			.id = "conditions_button",
			.enabled = static_cast<bool>(onConditions),
			.size = {sitka::kAuto, kButtonHeight},
			.label = "Conditions",
			.variant = sitka::ButtonVariant::Secondary,
			.onPress = onConditions,
		});
		addChild<sitka::Button>({
			.id = "outfits_button",
			.enabled = static_cast<bool>(onOutfits),
			.size = {sitka::kAuto, kButtonHeight},
			.label = "Outfits",
			.variant = sitka::ButtonVariant::Secondary,
			.onPress = onOutfits,
		});
		rooms = addChild<sitka::Button>({
			.id = "rooms_toggle",
			.enabled = static_cast<bool>(onRoomsToggle),
			.size = {sitka::kAuto, kButtonHeight},
			.label = "Rooms",
			.variant = sitka::ButtonVariant::Secondary,
			.onPress = onRoomsToggle,
		});
		tintRooms();

		// The wall view button is as wide as the widest label it can show, so a press that changes its label moves
		// nothing else in the centred bar. A grid of one cell holds a button for each view's label, drawn at no opacity
		// and taking neither the pointer nor focus, and the button itself: the cell is as wide as the widest of them,
		// measured by the layout in the button's own font and padding, and the button stretches across it.
		const sitka::Layout			 inTheCell{.gridColumn = sitka::line(1), .gridRow = sitka::line(1)};
		sitka::Layout				 itsOwnWidth = inTheCell;
		itsOwnWidth.justifySelf = sitka::AlignItems::Start;
		sitka::Ref<sitka::Component> cell = addChild<sitka::Component>({.id = "wall_view", .layout = {.display = sitka::Display::Grid}});
		for (const worldview::WallLook look : worldview::kWallLooks) {
			sitka::Ref<sitka::Button> width = cell.addChild<sitka::Button>({
				.id = std::string("wall_view_width_") + worldview::wallViewName(look),
				.enabled = false,
				.size = {sitka::kAuto, kButtonHeight},
				.layout = itsOwnWidth,
				.style = {.opacity = 0.0F},
				.pointerEvents = sitka::PointerEvents::None,
				.label = wallViewLabel(look),
				.variant = sitka::ButtonVariant::Secondary,
			});
			width.get()->setFocusable(false); // a control makes itself focusable as it mounts
		}
		wallView = cell.addChild<sitka::Button>({
			.id = "wall_view_toggle",
			.enabled = static_cast<bool>(onWallViewStep),
			.size = {sitka::kAuto, kButtonHeight},
			.layout = inTheCell,
			.label = wallViewLabel(wallLook),
			.variant = sitka::ButtonVariant::Secondary,
			.onPress = onWallViewStep,
		});
	}

	void GameplayBar::closeAllDropdowns() {
		for (const sitka::Ref<sitka::DropdownButton>& each : dropdowns) {
			if (sitka::DropdownButton* shown = each.get()) {
				shown->closeMenu();
			}
		}
	}

	void GameplayBar::setOrderItems(const std::vector<std::pair<std::string, std::string>>& kinds) {
		sitka::DropdownButton* shown = orders.get();
		if (shown == nullptr) {
			return;
		}
		std::vector<sitka::MenuItem> menu;
		menu.reserve(kinds.size() + 1);
		for (const auto& [id, label] : kinds) {
			menu.push_back(item("orders_menu_" + id, label, onOrderSelected, id));
		}
		menu.push_back(item("orders_menu_cancel", "Cancel", onOrderSelected, ""));
		shown->setItems(std::move(menu));
	}

	void GameplayBar::setProductionItems(const std::vector<std::pair<std::string, std::string>>& items) {
		sitka::DropdownButton* shown = production.get();
		if (shown == nullptr) {
			return;
		}
		std::vector<sitka::MenuItem> menu;
		menu.reserve(items.size());
		for (const auto& [defName, label] : items) {
			menu.push_back(item("production_menu_" + defName, label, onProductionSelected, defName));
		}
		shown->setItems(std::move(menu));
	}

	void GameplayBar::setRoomsActive(bool active) {
		if (roomsActive != active) {
			roomsActive = active;
			tintRooms();
		}
	}

	void GameplayBar::setWallLook(worldview::WallLook look) {
		wallLook = look;
		if (sitka::Button* button = wallView.get()) {
			button->setLabel(wallViewLabel(look));
		}
	}

	// Armed, the toggle takes the accent with a dark label; off, a quiet inset.
	void GameplayBar::tintRooms() {
		sitka::Button* button = rooms.get();
		if (button == nullptr) {
			return;
		}
		const sitka::Theme& theme = getContext()->getTheme();
		button->setStyle({
			.backgroundColor = theme.get(roomsActive ? tokens::color::accent : tokens::color::bgInset),
			.color = theme.get(roomsActive ? tokens::color::accentContrast : tokens::color::text),
		});
	}

} // namespace world_sim
