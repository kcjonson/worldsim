#include "WorkHeader.h"

#include "scenes/game/ui/components/CutText.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/shapes/Icon.h>

#include <string>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float kAvatar = 30.0F;
		constexpr float kEveryoneIcon = 20.0F;
		constexpr float kNameHeight = 16.0F;
		constexpr float kNameInset = 2.0F;
		constexpr float kChevron = 12.0F;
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
		// The heads are clipped at their own height, so what is pressed leaves room for its ring above and below.
		const float		  ring = focusRingReach(theme);
		const cedar::Vec2 bodyAt{0.0F, ring};
		const sitka::Size bodySize{sitka::percent(100.0F), kHeight - (2.0F * ring)};
		sitka::Ref<sitka::Component> body;
		if (everyone) {
			body = addChild<sitka::Component>({.position = bodyAt, .size = bodySize, .layout = stack});
		} else {
			body = addChild<HeaderPress>({
				.id = "dossier",
				.position = bodyAt,
				.size = bodySize,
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
			avatar = portrait.addChild<theme::Avatar>({.size = {kAvatar, kAvatar}, .seed = column.name});
		}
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
		});
		showHeading();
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
				 .inset = {.right = 0.0F, .bottom = kNameHeight + ring}},
			.style = press,
			.zIndex = 1,
			.onActivate = [this](HeaderPress& pressed) { onMenu(pressed, {0.0F, pressed.getSize().y}); },
		});
		menu.addChild<sitka::Icon>(
			{.size = {kChevron, kChevron}, .style = {.color = theme.get(tokens::color::textBright)}, .name = "chevronDown"}
		);
	}

	void WorkHeader::show(const WorkPrioritiesModel::Column& value, bool marked) {
		if (column.heading != value.heading) {
			column = value;
			showHeading();
		}
		if (theme::Avatar* portrait = avatar.get()) {
			portrait->setSelected(marked);
			sitka::Style shown = name.get()->getDeclaredStyle();
			shown.color = getContext()->getTheme().get(marked ? tokens::color::accent : tokens::color::textBright);
			name.get()->setStyle(shown);
		}
	}

	// Whole where it fits, else his first name cut to an ellipsis, with what tells him from another colonist after it.
	void WorkHeader::showHeading() {
		const float		  room = getSizeSpec().width.value - (2.0F * kNameInset);
		const std::size_t space = column.heading.find(' ');
		const std::string first = column.heading.substr(0, space);
		const std::string rest = space == std::string::npos ? std::string{} : column.heading.substr(space);
		sitka::Text&	  shown = *name.get();
		shown.setText(column.heading);
		if (shown.measureExtent().size.x > room) {
			shown.setText(rest);
			cutToFit(shown, first, room - shown.measureExtent().size.x);
			shown.setText(shown.getText() + rest);
		}
	}

} // namespace world_sim
