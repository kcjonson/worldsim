#include "scenes/landing/LandingSiteDetailsPanel.h"

#include "scenes/shared/SalalUi.h"

#include <theme/Panel.h>
#include <sitka/components/Badge.h>
#include <sitka/components/Divider.h>
#include <sitka/components/Stat.h>
#include <sitka/shapes/Icon.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

namespace world_sim {

	namespace {
		namespace family = sitka::tokens::font::family;
	}

	void LandingSiteDetailsPanel::mount(sitka::Ref<sitka::Component> host, const sitka::Theme& themeRef) {
		theme = &themeRef;
		sitka::Ref<::theme::Panel> frame = host.addChild<::theme::Panel>({
			.id = "landing_zone",
			.size = {sitka::percent(100.0F), 0.0F},
			.layout = {.flexGrow = 1.0F},
			.title = "Landing Zone",
			.kicker = "Site Analysis",
		});
		if (const ::theme::Panel* shown = frame.get()) {
			body = shown->body();
		}
	}

	void LandingSiteDetailsPanel::resetContent() {
		sitka::Component* shownBody = body.get();
		if (shownBody == nullptr) {
			return;
		}
		if (content.get() != nullptr) {
			shownBody->removeChild(content);
		}
		content = body.addChild<sitka::Component>({
			.id = "landing_details",
			.size = {sitka::percent(100.0F), 0.0F},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .gap = theme->get(tokens::spacing::space2),
				 .flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
	}

	// Coordinates: crosshair + teal mono readout.
	void LandingSiteDetailsPanel::addCoordinates(const std::string& coords) {
		sitka::Ref<sitka::Component> row =
			content.addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = 6.0F, .alignItems = sitka::AlignItems::Center}});
		row.addChild<sitka::Icon>({.size = {14.0F, 14.0F}, .style = {.color = theme->get(tokens::color::dataBright)}, .name = "crosshair"});
		row.addChild<sitka::Text>({
			.style = world_sim::text(*theme, {.family = family::mono, .size = tokens::fontSize::fsSm, .color = tokens::color::dataBright}),
			.text = coords,
		});
	}

	void LandingSiteDetailsPanel::showSurveying(const std::string& coords) {
		resetContent();
		if (content.get() == nullptr) {
			return;
		}
		addCoordinates(coords);
		content.addChild<sitka::Text>({
			.id = "landing_surveying",
			.style = world_sim::text(*theme, {.family = family::mono, .size = tokens::fontSize::fsSm, .color = tokens::color::textDim}),
			.text = "Surveying...",
		});
	}

	void LandingSiteDetailsPanel::show(const LandingSiteDetails& details) {
		resetContent();
		if (content.get() == nullptr) {
			return;
		}
		const float		space2 = theme->get(tokens::spacing::space2);
		const sitka::Style label = world_sim::text(
			*theme,
			{.family = family::mono,
			 .size = tokens::fontSize::fs2xs,
			 .color = tokens::color::textDim,
			 .tracking = tokens::letterSpacing::lsWider,
			 .transform = cedar::TextTransform::Uppercase}
		);

		addCoordinates(details.coords);

		// Biome-name header.
		if (!details.biomeName.empty()) {
			content.addChild<sitka::Text>({
				.size = {sitka::percent(100.0F), sitka::kAuto},
				.style = world_sim::text(
					*theme, {.family = family::display, .size = tokens::fontSize::fsXl, .color = tokens::color::textBright}
				),
				.text = details.biomeName,
				.wrap = true,
			});
		}

		if (details.recommended) {
			content.addChild<sitka::Badge>({.label = "Recommended", .tone = sitka::Tone::Positive, .dot = true});
		}

		// Stat row: temp range / rainfall.
		if (!details.tempRange.empty() || !details.rainfall.empty()) {
			sitka::Ref<sitka::Component> row =
				content.addChild<sitka::Component>({.size = {sitka::percent(100.0F), sitka::kAuto}, .layout = {.display = sitka::Display::Flex}});
			if (!details.tempRange.empty()) {
				row.addChild<sitka::Stat>(
					{.size = {sitka::percent(55.0F), sitka::kAuto},
					 .label = "Temp Range",
					 .value = details.tempRange,
					 .controlSize = sitka::ControlSize::Sm}
				);
			}
			if (!details.rainfall.empty()) {
				row.addChild<sitka::Stat>(
					{.label = "Rainfall", .value = details.rainfall, .tone = sitka::Tone::Info, .controlSize = sitka::ControlSize::Sm}
				);
			}
		}

		// Difficulty inset with skull pips.
		if (details.difficulty > 0) {
			sitka::Ref<sitka::Rectangle> row = content.addChild<sitka::Rectangle>({
				.size = {sitka::percent(100.0F), 36.0F},
				.layout =
					{.display = sitka::Display::Flex,
					 .padding = {0.0F, theme->get(tokens::spacing::space3), 0.0F, theme->get(tokens::spacing::space3)},
					 .alignItems = sitka::AlignItems::Center,
					 .justifyContent = sitka::JustifyContent::SpaceBetween},
				.style = {
					.backgroundColor = theme->get(tokens::color::bgInset),
					.borderColor = theme->get(tokens::color::lineHairline),
					.borderWidth = theme->get(tokens::border::bw),
					.borderRadius = theme->get(tokens::radius::rSm)
				},
			});
			row.addChild<sitka::Text>({.style = label, .text = "Difficulty"});
			sitka::Ref<sitka::Component> pips = row.addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = 3.0F}});
			for (int i = 0; i < 5; ++i) {
				pips.addChild<sitka::Icon>({
					.size = {15.0F, 15.0F},
					.style = {.color = theme->get(i < details.difficulty ? tokens::color::statusWarn : tokens::color::textFaint)},
					.name = "skull",
				});
			}
		}

		// Field report: the water verdict headline plus the survey sections.
		content.addChild<sitka::Divider>({.size = {sitka::percent(100.0F), sitka::kAuto}, .label = "Field Report"});
		sitka::Style verdict = world_sim::text(*theme, {.size = tokens::fontSize::fsSm});
		verdict.color = details.verdictColor;
		content.addChild<sitka::Text>({.size = {sitka::percent(100.0F), sitka::kAuto}, .style = verdict, .text = details.verdict, .wrap = true});

		const sitka::Style rowLabel = world_sim::text(*theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim});
		for (const auto& section : details.sections) {
			content.addChild<sitka::Text>({.margin = {space2, 0.0F, 0.0F, 0.0F}, .style = label, .text = section.header});
			for (const auto& row : section.rows) {
				sitka::Ref<sitka::Component> line = content.addChild<sitka::Component>({
					.size = {sitka::percent(100.0F), sitka::kAuto},
					.layout = {.display = sitka::Display::Flex, .justifyContent = sitka::JustifyContent::SpaceBetween},
				});
				line.addChild<sitka::Text>({.style = rowLabel, .text = row.label});
				sitka::Style value = world_sim::text(*theme, {.family = family::mono, .size = tokens::fontSize::fsSm});
				value.color = row.accent;
				line.addChild<sitka::Text>({.style = value, .text = row.value});
			}
		}
	}

} // namespace world_sim
