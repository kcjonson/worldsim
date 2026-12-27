#include "ChoiceRow.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/shapes/Text.h>

#include <string>
#include <vector>

namespace world_sim {

	namespace {
		constexpr float kChoiceWidth = 220.0F; // a long name whole, which a Select doesn't cut

		std::vector<sitka::SelectOption> selectOptions(const std::vector<ChoiceSlot::Option>& options) {
			std::vector<sitka::SelectOption> made;
			made.reserve(options.size());
			for (const ChoiceSlot::Option& option : options) {
				made.push_back({.label = option.label, .value = option.value});
			}
			return made;
		}
	} // namespace

	void ChoiceRow::show(const ChoiceSlot& shown) {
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

	void ChoiceRow::onMount() {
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

} // namespace world_sim
