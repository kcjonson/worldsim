#include "scenes/shared/LoadFailureView.h"

#include "scenes/shared/SalalUi.h"

#include <theme/Panel.h>
#include <sitka/Context.h>
#include <sitka/shapes/Text.h>
#include <cedar/utils/Log.h>
#include <cedar/utils/LogFile.h>

#include <algorithm>
#include <filesystem>
#include <format>

namespace world_sim {

	namespace {
		namespace family = sitka::tokens::font::family;

		// Wide enough that a message naming a file, its element, and its attribute takes a line or two; well inside
		// the smallest canvas's 1481 ui px.
		constexpr float kWidth = 960.0F;
		constexpr float kScrollbarReserve = 10.0F;
	} // namespace

	void logLoadFailure(std::string_view scene, const std::vector<std::string>& messages) {
		for (const std::string& message : messages) {
			LOG_ERROR(Game, "%.*s - %s", static_cast<int>(scene.size()), scene.data(), message.c_str());
		}
	}

	LoadFailureView::LoadFailureView(const Args& args)
		: messages(args.messages),
		  instruction(args.instruction) {}

	void LoadFailureView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		setSize({kWidth, sitka::kAuto});
		setLayout({.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column});
		const sitka::Ref<::theme::Panel> panel = addChild<::theme::Panel>({
			.id = "load_failure_panel",
			.title = "Loading failed",
			.variant = ::theme::PanelVariant::Inset,
			.accent = ::theme::PanelAccent::None,
		});
		sitka::Ref<sitka::Component>		  body = panel.get()->body();
		const auto					  line = [&theme](sitka::ColorToken color) {
			   return world_sim::text(theme, {.family = family::mono, .size = tokens::fontSize::fsXs, .color = color});
		};

		const sitka::Ref<sitka::Component> list = body.addChild<sitka::Component>({
			.id = "load_failure_messages",
			.maxSize = {sitka::kAuto, kMessagesMaxHeight},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .gap = theme.get(tokens::spacing::space2),
				 .padding = {0.0F, kScrollbarReserve, 0.0F, 0.0F}},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
		const std::size_t shown = std::min(messages.size(), kShownMessages);
		for (std::size_t index = 0; index < shown; ++index) {
			list.addChild<sitka::Text>(
				{.id = "load_failure_message", .style = line(tokens::color::statusCrit), .text = messages[index], .wrap = true}
			);
		}
		if (messages.size() > shown) {
			body.addChild<sitka::Text>(
				{.id = "load_failure_more",
				 .style = line(tokens::color::textDim),
				 .text = std::format("and {} more", messages.size() - shown)}
			);
		}
		const std::filesystem::path logFile = cedar::logFilePath();
		if (!logFile.empty()) {
			body.addChild<sitka::Text>(
				{.id = "load_failure_log",
				 .margin = {theme.get(tokens::spacing::space2), 0.0F, 0.0F, 0.0F},
				 .style = line(tokens::color::textFaint),
				 .text = "Full log: " + logFile.string(),
				 .wrap = true}
			);
		}
		body.addChild<sitka::Text>(
			{.id = "load_failure_instruction",
			 .margin = {theme.get(tokens::spacing::space2), 0.0F, 0.0F, 0.0F},
			 .style = world_sim::text(
				 theme,
				 {.family = family::mono,
				  .size = tokens::fontSize::fsXs,
				  .color = tokens::color::text,
				  .tracking = tokens::letterSpacing::lsWide,
				  .transform = cedar::TextTransform::Uppercase}
			 ),
			 .text = instruction}
		);
	}

} // namespace world_sim
