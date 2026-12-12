#include "ZoomControl.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Button.h>

#include <string>

namespace world_sim {

	namespace {
		constexpr float kButtonSize = 28.0F;
		constexpr float kSpacing = 4.0F;
	} // namespace

	ZoomControl::ZoomControl(const Args& args)
		: onZoomIn(args.onZoomIn),
		  onZoomOut(args.onZoomOut),
		  onZoomReset(args.onZoomReset) {}

	void ZoomControl::onMount() {
		setLayout(
			{.display = sitka::Display::Flex,
			 .flexDirection = sitka::FlexDirection::Column,
			 .gap = kSpacing,
			 .alignItems = sitka::AlignItems::Center}
		);
		const auto zoomButton = [&](const char* id, const char* icon, const std::function<void()>& onPress) {
			addChild<sitka::Button>(
				{.id = id, .size = {kButtonSize, kButtonSize}, .icon = icon, .variant = sitka::ButtonVariant::Primary, .onPress = onPress}
			);
		};
		zoomButton("btn_zoom_in", "zoom_in", onZoomIn);
		zoomButton("btn_zoom_reset", "zoom_reset", onZoomReset);
		zoomButton("btn_zoom_out", "zoom_out", onZoomOut);
		sitka::Style label = world_sim::text(
			getContext()->getTheme(),
			{.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fsXs, .color = tokens::color::textDim}
		);
		label.textAlign = cedar::HorizontalAlign::Center;
		readout = addChild<sitka::Text>({.id = "zoom_percent", .size = {kButtonSize, sitka::kAuto}, .style = label, .text = "100%"});
		setZoomPercent(zoomPercent);
	}

	void ZoomControl::setZoomPercent(int percent) {
		zoomPercent = percent;
		if (sitka::Text* shown = readout.get()) {
			shown->setText(std::to_string(zoomPercent) + "%");
		}
	}

} // namespace world_sim
