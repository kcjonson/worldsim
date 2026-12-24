#include "ClothingSlotSidebar.h"

#include "scenes/game/ui/components/CutText.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Tooltip.h>

#include <algorithm>
#include <cstddef>

namespace world_sim {

	namespace {

		constexpr float kPad = 12.0F;
		constexpr float kAboutHeight = 62.0F; // a name of two lines over an issue of two, so that neither moves what is below
		constexpr float kRing = 24.0F;		  // sitka::RadioGroup's ring, and the gap to its label

	} // namespace

	ClothingSlotSidebar::ClothingSlotSidebar(const Args& args)
		: onChoose(args.onChoose),
		  onTick(args.onTick) {}

	void ClothingSlotSidebar::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		setStyle({
			.backgroundColor = theme.get(tokens::color::bgInset),
			.borderColor = theme.get(tokens::color::lineEdge),
			.borderWidth = theme.get(tokens::border::bw),
			.borderRadius = theme.get(tokens::radius::rSm),
		});
		setOverflow(sitka::Overflow::Scroll);
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = theme.get(tokens::spacing::space1);
		column.padding = kPad;
		column.flexShrink = 0.0F;
		setLayout(column);

		const sitka::Layout fixed{.flexShrink = 0.0F};
		heading = addChild<sitka::Text>(
			{.layout = fixed, .style = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::textBright})}
		);
		about = addChild<sitka::Component>({
			.minSize = {sitka::kAuto, kAboutHeight},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = 2.0F, .flexShrink = 0.0F},
		});
		text = about.addChild<sitka::Text>({.id = "slot_text", .wrap = true});
		issueLine =
			about.addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space1)}});
		const sitka::Style warning = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::statusWarn});
		issueLine.addChild<sitka::Text>({.layout = fixed, .style = warning, .text = "!"});
		issue = issueLine.addChild<sitka::Text>(
			{.id = "slot_issue", .size = {0.0F, sitka::kAuto}, .layout = {.flexGrow = 1.0F}, .style = warning, .wrap = true}
		);
		choicesBox = addChild<sitka::Component>({.layout = fixed});
		detail = addChild<sitka::Text>(
			{.id = "slot_detail",
			 .margin = {0.0F, 0.0F, 0.0F, kRing},
			 .layout = fixed,
			 .style = world_sim::text(theme, {.size = tokens::fontSize::fsBase, .color = tokens::color::text}),
			 .wrap = true}
		);
		choiceProbe = addChild<sitka::Text>({.visible = false});
		tree = addChild<ClothingTypeTree>(
			{.id = "slot_types",
			 .margin = {theme.get(tokens::spacing::space1), 0.0F, 0.0F, 0.0F},
			 .layout = fixed,
			 .onTick = [this](const std::optional<outfits::TypePath>& at, bool ticked) { onTick(at, ticked); }}
		);
	}

	void ClothingSlotSidebar::show(const ClothingSlotSidebarData& data) {
		const sitka::Theme& theme = getContext()->getTheme();
		if (data.of != shownOf) {
			shownOf = data.of;
			scrollTo({0.0F, 0.0F});
		}
		heading.get()->setText(data.heading);
		about.get()->setVisible(!data.text.empty() || !data.issue.empty());
		text.get()->setVisible(!data.text.empty());
		text.get()->setText(data.text);
		text.get()->setStyle(
			world_sim::text(
				theme, {.size = tokens::fontSize::fsBase, .color = data.isEmpty ? tokens::color::textFaint : tokens::color::text}
			)
		);
		issueLine.get()->setVisible(!data.issue.empty());
		issue.get()->setText(data.issue);
		showChoices(data);
		detail.get()->setVisible(!data.detail.empty());
		detail.get()->setText(data.detail);
		tree.get()->setVisible(!data.types.empty());
		tree.get()->show(data.types.empty() ? std::string{} : data.of, data.types);
	}

	void ClothingSlotSidebar::showChoices(const ClothingSlotSidebarData& data) {
		if (data.choices != shownChoices) {
			shownChoices = data.choices;
			bool wasFocused = false;
			if (const sitka::RadioGroup* old = choices.get()) {
				wasFocused = std::ranges::any_of(old->getChildren(), [this](sitka::ComponentId option) {
					return getContext()->find(option)->isFocused();
				});
				choicesBox.get()->removeChild(choices);
			}
			const float				 room = getSizeSpec().width.value - (2.0F * kPad) - kRing;
			std::vector<std::string> labels;
			for (const std::string& choice : data.choices) {
				cutToFit(*choiceProbe.get(), choice, room);
				labels.push_back(choiceProbe.get()->getText());
			}
			choices = choicesBox.addChild<sitka::RadioGroup>(
				{.id = "slot_choices", .options = labels, .selected = data.chosen, .onChange = [this](int choice) { onChoose(choice); }}
			);
			const std::vector<sitka::ComponentId>& options = choices.get()->getChildren();
			for (std::size_t index = 0; index < options.size(); ++index) {
				if (labels[index] != data.choices[index]) {
					getContext()->find(options[index])->setTooltip(sitka::tooltip({.description = data.choices[index]}));
				}
			}
			if (wasFocused) {
				getContext()->find(options[static_cast<std::size_t>(data.chosen)])->focus();
			}
		}
		if (sitka::RadioGroup* shown = choices.get()) {
			shown->setSelected(data.chosen);
		}
		choicesBox.get()->setVisible(!data.choices.empty());
	}

} // namespace world_sim
