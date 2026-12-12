#include "BuildMenu.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Button.h>
#include <sitka/shapes/Text.h>

namespace world_sim {

	namespace {
		constexpr float kPadding = 10.0F;
		constexpr float kTitleHeight = 24.0F;
		constexpr float kButtonHeight = 32.0F;
		constexpr float kButtonSpacing = 4.0F;
	} // namespace

	BuildMenu::BuildMenu(const Args& args)
		: onSelect(args.onSelect),
		  onClose(args.onClose) {}

	void BuildMenu::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		if (getSizeSpec().width.isAuto()) {
			setSize({kWidth, getSizeSpec().height});
		}
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = kPadding;
		column.padding = kPadding;
		setLayout(column);
		setStyle(
			sitka::Style{
				.backgroundColor = theme.get(tokens::color::bgPanelRaised),
				.borderColor = theme.get(tokens::color::lineEdge),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rMd),
			}
				.extend(getDeclaredStyle())
		);
		setOnKeyDown([this](sitka::KeyEvent& event) {
			if (event.type == sitka::KeyEvent::Type::Cancel && onClose) {
				onClose();
				event.consume();
			}
		});

		sitka::Style title = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::textBright});
		title.textAlign = cedar::HorizontalAlign::Center;
		title.verticalAlign = cedar::VerticalAlign::Middle;
		addChild<sitka::Text>({.id = "build_menu_title", .size = {sitka::percent(100.0F), kTitleHeight}, .style = title, .text = "Build"});
		list = addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kButtonSpacing}}
		);
		showItems();
	}

	void BuildMenu::setItems(const std::vector<BuildMenuItem>& value) {
		items = value;
		showItems();
	}

	void BuildMenu::showItems() {
		sitka::Component* column = list.get();
		if (column == nullptr) {
			return;
		}
		const auto press = [this](const std::string& defName) {
			return [this, defName]() {
				if (onSelect) {
					onSelect(defName);
				}
			};
		};
		column->reconcileChildren(
			items,
			[](const BuildMenuItem& item) { return item.defName; },
			[&](const BuildMenuItem& item) -> sitka::Ref<sitka::Component> {
				return column->addChild<sitka::Button>({
					.id = "build_item",
					.size = {sitka::kAuto, kButtonHeight},
					.label = item.label,
					.variant = sitka::ButtonVariant::Secondary,
					.onPress = press(item.defName),
				});
			},
			[](sitka::Component& row, const BuildMenuItem& item) { static_cast<sitka::Button&>(row).setLabel(item.label); }
		);
	}

} // namespace world_sim
