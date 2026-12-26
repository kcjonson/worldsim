#include "EquippedTabView.h"
#include "TabStyles.h"
#include "scenes/game/ui/components/CutSelectLabel.h"
#include "scenes/game/ui/components/CutText.h"

#include <sitka/Context.h>
#include <sitka/components/Tooltip.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Variants.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		constexpr float kSidebarWidth = 228.0F;
		constexpr float kOutfitWidth = 200.0F;
		constexpr float kMostConditionsLabel = 340.0F; // the button has as much, and its padding, beside "Copy to..."

		const char* const kConditionsOf = "'s conditions"; // after a name

	} // namespace

	EquippedTabView::EquippedTabView(const Args& newArgs)
		: args(newArgs) {}

	void EquippedTabView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		const float			gap = theme.get(tokens::spacing::space3);
		// The tab area clips, so its edges leave the focus rings their room.
		const float	  ring = focusRingReach(theme);
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = gap;
		column.padding = ring;
		column.flexShrink = 0.0F;
		setLayout(column);

		sitka::Ref<sitka::Component> top = addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .gap = gap, .alignItems = sitka::AlignItems::Center}}
		);
		top.addChild<sitka::Text>({.style = tabs::headingText(theme), .text = "Outfit"});
		outfit = top.addChild<sitka::Select>(
			{.id = "equipped_outfit",
			 .size = {kOutfitWidth, sitka::kAuto},
			 .controlSize = sitka::ControlSize::Sm,
			 .onChange = args.onAssign}
		);
		outfitProbe = top.addChild<sitka::Text>({.visible = false});

		sitka::Ref<sitka::Component> middle = addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = gap}});
		slots = middle.addChild<ClothingSlotBoxes>(
			{.id = "equipped_slots", .size = {0.0F, sitka::kAuto}, .layout = {.flexGrow = 1.0F}, .onSelect = args.onSelect}
		);
		figure = slots.get()->middle().addChild<ClothingFigure>({.id = "equipped_figure"});
		sidebar = middle.addChild<ClothingSlotSidebar>(
			{.id = "equipped_sidebar",
			 .size = {kSidebarWidth, ClothingSlotBoxes::kHeight},
			 .onChoose = args.onChoose,
			 .onTick = args.onTick}
		);

		sitka::Ref<sitka::Component> buttons = addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = gap}});
		copyButton = buttons.addChild<sitka::Button>({
			.id = "equipped_copy",
			.label = "Copy to...",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { CopyClothingMenu::open(*copyButton.get(), {.id = "copy_clothing", .colonists = others, .onCopy = args.onCopy}); },
		});
		conditionsButton = buttons.addChild<sitka::Button>({
			.id = "equipped_conditions",
			.label = kConditionsOf,
			.controlSize = sitka::ControlSize::Sm,
			.onPress = args.onConditions,
		});
		update({});
	}

	void EquippedTabView::update(const EquippedData& equipped) {
		if (equipped.outfits != shownOutfits) { // the list closes as it is set
			shownOutfits = equipped.outfits;
			std::vector<sitka::SelectOption> options;
			for (const EquippedData::OutfitChoice& choice : shownOutfits) {
				options.push_back({.label = cutSelectLabel(*outfit.get(), *outfitProbe.get(), choice.label), .value = choice.value});
			}
			outfit.get()->setOptions(std::move(options));
			outfit.get()->setEnabled(shownOutfits.size() > 1);
		}
		outfit.get()->setValue(equipped.assigned);
		const auto assigned = std::ranges::find(shownOutfits, equipped.assigned, &EquippedData::OutfitChoice::value);
		const bool isCut = assigned != shownOutfits.end() && outfit.get()->getSelectedLabel() != assigned->label;
		outfit.get()->setTooltip(isCut ? sitka::tooltip({.description = assigned->label}) : TooltipOpener{});
		figure.get()->show(equipped.person);
		slots.get()->show(equipped.slots, equipped.selected);
		sidebar.get()->show(equipped.sidebar);
		others = equipped.others;
		copyButton.get()->setEnabled(!others.empty());
		nameConditions(equipped.name);
	}

	// A long name is cut and what follows it isn't.
	void EquippedTabView::nameConditions(const std::string& name) {
		sitka::Button& button = *conditionsButton.get();
		auto&		   label = static_cast<sitka::Text&>(*getContext()->find(button.getChildren().front()));
		label.setText(kConditionsOf);
		cutToFit(label, name, kMostConditionsLabel - label.measureExtent().size.x);
		const std::string shown = label.getText();
		button.setLabel(shown + kConditionsOf);
		button.setTooltip(shown != name ? sitka::tooltip({.description = name + kConditionsOf}) : TooltipOpener{});
	}

} // namespace world_sim
