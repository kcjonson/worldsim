#include "WorkHeader.h"

#include "scenes/shared/SalalUi.h"

#include <theme/Avatar.h>

#include <sitka/Context.h>
#include <sitka/components/Control.h>
#include <sitka/shapes/Icon.h>

#include <utility>

namespace world_sim {

	namespace {

		constexpr float kAvatar = 30.0F;
		constexpr float kEveryoneIcon = 20.0F;
		constexpr float kNameHeight = 16.0F;
		constexpr float kNameInset = 2.0F;
		constexpr float kChevron = 10.0F;
		constexpr float kChevronBox = 16.0F;

		constexpr cedar::Color kClear{0.0F, 0.0F, 0.0F, 0.0F};

		// Something to press that is only what it holds: the portrait and name, or the chevron.
		class HeaderPress : public sitka::Control {
		  public:
			struct Args {
				UI_COMMON_ARGS
				std::function<void(HeaderPress&)> onActivate;
			};

			explicit HeaderPress(const Args& args)
				: onActivate(args.onActivate) {}

			[[nodiscard]] const char* typeName() const override { return "HeaderPress"; }

		  protected:
			void activate() override { onActivate(*this); }

		  private:
			std::function<void(HeaderPress&)> onActivate;
		};

	} // namespace

	WorkHeader::WorkHeader(const Args& args)
		: column(args.column),
		  everyone(args.everyone),
		  onOpen(args.onOpen),
		  onMenu(args.onMenu) {}

	void WorkHeader::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		const sitka::Layout stack{
			.display = sitka::Display::Flex,
			.flexDirection = sitka::FlexDirection::Column,
			.alignItems = sitka::AlignItems::Center,
			.justifyContent = sitka::JustifyContent::End,
		};
		const sitka::Style press{.backgroundColor = kClear, .borderRadius = theme.get(tokens::radius::rSm)};
		sitka::Ref<sitka::Component> body;
		if (everyone) {
			body = addChild<sitka::Component>({.size = {sitka::percent(100.0F), sitka::percent(100.0F)}, .layout = stack});
		} else {
			body = addChild<HeaderPress>({
				.id = "dossier",
				.size = {sitka::percent(100.0F), sitka::percent(100.0F)},
				.layout = stack,
				.style = press,
				.onPointerUp =
					[this](sitka::PointerEvent& event) {
						if (event.button == sitka::MouseButton::Right) {
							onMenu(*event.currentTarget, event.local);
							event.consume();
						}
					},
				.onActivate = [this](HeaderPress& /*pressed*/) { onOpen(); },
			});
		}
		const sitka::Ref<sitka::Component> portrait = body.addChild<sitka::Component>({
			.size = {kAvatar, kAvatar},
			.layout =
				{.display = sitka::Display::Flex, .alignItems = sitka::AlignItems::Center, .justifyContent = sitka::JustifyContent::Center},
		});
		if (everyone) {
			portrait.addChild<sitka::Icon>({
				.size = {kEveryoneIcon, kEveryoneIcon},
				.style = {.color = theme.get(tokens::color::textDim)},
				.name = "users",
			});
		} else {
			portrait.addChild<theme::Avatar>({.size = {kAvatar, kAvatar}, .seed = column.name});
		}
		// Cut at the column's edge rather than run into the next name.
		const sitka::Ref<sitka::Component> nameBox = body.addChild<sitka::Component>({
			.size = {sitka::percent(100.0F), kNameHeight},
			.layout =
				{.display = sitka::Display::Flex,
				 .padding = {0.0F, kNameInset},
				 .alignItems = sitka::AlignItems::Center,
				 .justifyContent = sitka::JustifyContent::Center},
			.overflow = sitka::Overflow::Clip,
		});
		name = nameBox.addChild<sitka::Text>({
			.layout = {.flexShrink = 0.0F},
			.style = world_sim::text(
				theme,
				{.family = sitka::tokens::font::family::display, .size = tokens::fontSize::fsXs, .color = tokens::color::textBright}
			),
			.text = column.heading,
		});
		if (everyone) {
			return;
		}
		// Over the portrait's box, whose own press covers the whole head.
		const sitka::Ref<HeaderPress> menu = addChild<HeaderPress>({
			.id = "menu",
			.size = {kChevronBox, kAvatar},
			.layout =
				{.display = sitka::Display::Flex,
				 .alignItems = sitka::AlignItems::Center,
				 .justifyContent = sitka::JustifyContent::Center,
				 .position = sitka::Position::Absolute,
				 .inset = {.right = 0.0F, .bottom = kNameHeight}},
			.style = press,
			.zIndex = 1,
			.onActivate = [this](HeaderPress& pressed) { onMenu(pressed, {0.0F, pressed.getSize().y}); },
		});
		menu.addChild<sitka::Icon>(
			{.size = {kChevron, kChevron}, .style = {.color = theme.get(tokens::color::textDim)}, .name = "chevronDown"}
		);
	}

	void WorkHeader::setHeading(const std::string& heading) {
		if (sitka::Text* shown = name.get(); shown != nullptr && column.heading != heading) {
			column.heading = heading;
			shown->setText(heading);
		}
	}

} // namespace world_sim
