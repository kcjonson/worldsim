#include "ChoiceRow.h"

#include "CutSelectLabel.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <string>
#include <vector>

namespace world_sim {

	namespace {
		constexpr float kChoiceWidth = 220.0F; // a long name whole
	} // namespace

	void ChoiceRow::offer(const std::vector<ChoiceSlot::Option>& options) {
		std::vector<sitka::SelectOption> made;
		made.reserve(options.size());
		for (const ChoiceSlot::Option& option : options) {
			made.push_back({.label = cutSelectLabel(*select.get(), *probe.get(), option.label), .value = option.value});
		}
		select.get()->setOptions(std::move(made));
	}

	void ChoiceRow::show(const ChoiceSlot& shown) {
		sitka::Select* field = select.get();
		if (field == nullptr) {
			return;
		}
		if (shown.options != choice.options) {
			offer(shown.options);
		}
		if (field->getValue() != shown.value) {
			field->setValue(shown.value);
		}
		choice = shown;
	}

	void ChoiceRow::onMount() {
		sitka::Component::onMount();
		const sitka::Theme& theme = getContext()->getTheme();
		setLayout({.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space2), .alignItems = sitka::AlignItems::Center});
		addChild<sitka::Text>(
			{.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text}), .text = choice.label + ":"}
		);
		probe = addChild<sitka::Text>({.visible = false});
		select = addChild<sitka::Select>({
			.size = {kChoiceWidth, sitka::kAuto},
			.controlSize = sitka::ControlSize::Sm,
			.onChange = [this](const std::string& chosen) { choice.onChoose(chosen); },
		});
		offer(choice.options);
		select.get()->setValue(choice.value);
	}

} // namespace world_sim
