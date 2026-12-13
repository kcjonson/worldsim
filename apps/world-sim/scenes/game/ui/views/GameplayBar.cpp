#include "GameplayBar.h"

#include "scenes/shared/SalalUi.h"

#include <world/rendering/WallView.h>

#include <sitka/Context.h>

namespace world_sim {

	namespace {

		constexpr float kButtonHeight = 36.0F;
		constexpr float kButtonSpacing = 8.0F;
		constexpr float kHorizontalPadding = 12.0F;
		// Holds the wall view button's longest label, so a press that changes the label moves nothing else in the bar.
		constexpr float kWallViewMinimumWidth = 124.0F;

		sitka::MenuItem item(std::string label, const std::function<void(const std::string&)>& callback, std::string value) {
			return {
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
		: onProductionSelected(args.onProductionSelected),
		  onStructureSelected(args.onStructureSelected),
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
		dropdown(
			"build_dropdown",
			"Build",
			{item("Foundation", onStructureSelected, "foundation"),
			 item("Wall", onStructureSelected, "wall"),
			 item("Door", onStructureSelected, "door"),
			 item("Window", onStructureSelected, "window")}
		);
		production = dropdown("production_dropdown", "Production", {});
		// Placeholders: no zone system exists yet, this holds the slot the zones work will fill.
		dropdown(
			"zones_dropdown",
			"Zones",
			{{.label = "Stockpile", .enabled = false}, {.label = "Growing", .enabled = false}, {.label = "Dumping", .enabled = false}}
		);

		rooms = addChild<sitka::Button>({
			.id = "rooms_toggle",
			.enabled = static_cast<bool>(onRoomsToggle),
			.size = {sitka::kAuto, kButtonHeight},
			.label = "Rooms",
			.variant = sitka::ButtonVariant::Secondary,
			.onPress = onRoomsToggle,
		});
		tintRooms();

		wallView = addChild<sitka::Button>({
			.id = "wall_view_toggle",
			.enabled = static_cast<bool>(onWallViewStep),
			.size = {sitka::kAuto, kButtonHeight},
			.minSize = {kWallViewMinimumWidth, sitka::kAuto},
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

	void GameplayBar::setProductionItems(const std::vector<std::pair<std::string, std::string>>& items) {
		sitka::DropdownButton* shown = production.get();
		if (shown == nullptr) {
			return;
		}
		std::vector<sitka::MenuItem> menu;
		menu.reserve(items.size());
		for (const auto& [defName, label] : items) {
			menu.push_back(item(label, onProductionSelected, defName));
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
