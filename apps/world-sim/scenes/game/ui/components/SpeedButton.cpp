#include "SpeedButton.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>

namespace world_sim {

	namespace {
		constexpr float kButtonSize = 28.0F;
		constexpr float kIconSize = 16.0F;
	} // namespace

	SpeedButton::SpeedButton(const Args& args)
		: iconName(args.icon),
		  onPress(args.onPress) {}

	void SpeedButton::onMount() {
		Control::onMount();
		setSize({kButtonSize, kButtonSize});
		setLayout({.display = sitka::Display::Flex, .alignItems = sitka::AlignItems::Center, .justifyContent = sitka::JustifyContent::Center});
		icon = addChild<sitka::Icon>({.size = {kIconSize, kIconSize}, .name = iconName});
		tint();
	}

	void SpeedButton::setCurrent(bool value) {
		if (current != value) {
			current = value;
			tint();
		}
	}

	void SpeedButton::activate() {
		if (onPress) {
			onPress();
		}
	}

	void SpeedButton::tint() {
		if (getContext() == nullptr) {
			return;
		}
		const sitka::Theme& theme = getContext()->getTheme();
		setStyle({
			.backgroundColor = theme.get(current ? tokens::color::accent : tokens::color::bgInset),
			.borderColor = theme.get(current ? tokens::color::accent : tokens::color::lineEdge),
			.borderWidth = theme.get(tokens::border::bw),
			.borderRadius = theme.get(tokens::radius::rMd),
		});
		if (sitka::Icon* shown = icon.get()) {
			shown->setStyle({.color = theme.get(current ? tokens::color::accentContrast : tokens::color::textDim)});
		}
	}

} // namespace world_sim
