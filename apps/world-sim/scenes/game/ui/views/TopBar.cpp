#include "TopBar.h"

#include "scenes/shared/SalalUi.h"

#include <cedar/primitives/Primitives.h>
#include <sitka/Context.h>
#include <sitka/components/Button.h>
#include <sitka/shapes/Circle.h>

#include <format>
#include <numbers>
#include <string>

namespace world_sim {

	namespace {
		constexpr float kPadH = 12.0F;
		constexpr float kSpeedSpacing = 2.0F;
		constexpr float kPillPadding = 4.0F;
		constexpr float kMenuWidth = 64.0F;
		constexpr float kMenuHeight = 28.0F;
		constexpr float kBellSize = 28.0F;
		constexpr float kMarkHalf = 8.0F;	// the colony mark's outer half-diagonal
		constexpr float kSubDot = 2.8F;		// the sub-line's middot
		constexpr float kFootAlpha = 0.86F; // the background's alpha at its foot
	} // namespace

	TopBar::TopBar(const Args& args)
		: onPause(args.onPause),
		  onSpeedChange(args.onSpeedChange),
		  onMenuClick(args.onMenuClick),
		  colonyName(args.colonyName) {}

	void TopBar::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		const sitka::Size	 spec = getSizeSpec();
		setSize({spec.width.isAuto() ? sitka::percent(100.0F) : spec.width, spec.height.isAuto() ? sitka::Length(kHeight) : spec.height});
		sitka::Layout row = getLayout();
		row.display = sitka::Display::Flex;
		row.flexDirection = sitka::FlexDirection::Row;
		row.alignItems = sitka::AlignItems::Center;
		row.padding = {0.0F, kPadH};
		setLayout(row);
		setStyle(sitka::Style{.backgroundColor = theme.get(tokens::color::bgBase)}.extend(getDeclaredStyle()));

		addChild<sitka::Rectangle>({
			.size = {sitka::kAuto, theme.get(tokens::border::bw)},
			.layout = {.position = sitka::Position::Absolute, .inset = {.right = 0.0F, .bottom = 0.0F, .left = 0.0F}},
			.style = {.backgroundColor = theme.get(tokens::color::lineHairline)},
		});

		// The two sides start from nothing and grow alike, so the clock sits at the bar's centre.
		sitka::Ref<sitka::Component> left = addChild<sitka::Component>({
			.size = {0.0F, sitka::kAuto},
			.layout = {
				.display = sitka::Display::Flex,
				.gap = theme.get(tokens::spacing::space3),
				.alignItems = sitka::AlignItems::Center,
				.flexGrow = 1.0F
			},
		});

		// The colony mark: three squares a quarter turned, each inside the last, so they nest rather than
		// overlap.
		sitka::Ref<sitka::Component> mark = left.addChild<sitka::Component>({.size = {kMarkHalf * 2.0F, kMarkHalf * 2.0F}});
		sitka::Ref<sitka::Component> inside = mark;
		float				   insideSide = kMarkHalf * 2.0F;
		const auto			   diamond = [&](float half, sitka::ColorToken color, bool turned) {
			const float side = half * std::numbers::sqrt2_v<float>;
			const float offset = (insideSide - side) * 0.5F;
			inside = inside.addChild<sitka::Rectangle>({
							.position = {offset, offset},
							.size = {side, side},
							.transform = {.rotate = turned ? std::numbers::pi_v<float> * 0.25F : 0.0F},
							.style = {.backgroundColor = theme.get(color)},
			});
			insideSide = side;
		};
		diamond(kMarkHalf, tokens::color::accent, true);
		diamond(kMarkHalf - 3.0F, tokens::color::bgBase, false);
		diamond(kMarkHalf - 5.5F, tokens::color::accent, false);

		sitka::Ref<sitka::Component> identity = left.addChild<sitka::Component>({
			.layout = {
				.display = sitka::Display::Flex,
				.flexDirection = sitka::FlexDirection::Column,
				.gap = theme.get(tokens::spacing::space05),
				.alignItems = sitka::AlignItems::Start
			},
		});
		identity.addChild<sitka::Text>(
			{.id = "top_bar_colony",
			 .style = world_sim::text(
				 theme, {.family = sitka::tokens::font::family::display, .size = tokens::fontSize::fsMd, .color = tokens::color::textBright}
			 ),
			 .text = colonyName}
		);
		sitka::Ref<sitka::Component> sub = identity.addChild<sitka::Component>({
			.layout = {
				.display = sitka::Display::Flex,
				.gap = theme.get(tokens::spacing::space15) - (kSubDot * 0.5F),
				.alignItems = sitka::AlignItems::Center
			},
		});
		const sitka::Style		   subStyle = world_sim::text(
			   theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fs2xs, .color = tokens::color::textFaint}
		   );
		survivors = sub.addChild<sitka::Text>({.id = "top_bar_survivors", .style = subStyle});
		// A drawn middot: the font's symbols aren't the theme's iconography.
		sub.addChild<sitka::Circle>({.size = {kSubDot, kSubDot}, .style = {.backgroundColor = theme.get(tokens::color::textFaint)}});
		sol = sub.addChild<sitka::Text>({.id = "top_bar_sol", .style = subStyle});

		sitka::Ref<sitka::Component> centre = addChild<sitka::Component>({
			.layout = {.display = sitka::Display::Flex, .gap = theme.get(tokens::spacing::space2), .alignItems = sitka::AlignItems::Center},
		});
		day = centre.addChild<sitka::Text>(
			{.id = "top_bar_day",
			 .style = world_sim::text(
				 theme, {.family = sitka::tokens::font::family::display, .size = tokens::fontSize::fsMd, .color = tokens::color::textBright}
			 )}
		);
		sitka::Style seasonStyle = world_sim::text(
			theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fsXs, .color = tokens::color::data}
		);
		seasonStyle.letterSpacing = theme.get(tokens::fontSize::fsXs) * theme.get(tokens::letterSpacing::lsWide);
		seasonStyle.textTransform = cedar::TextTransform::Uppercase;
		season = centre.addChild<sitka::Text>({.id = "top_bar_season", .style = seasonStyle});
		clock = centre.addChild<sitka::Text>(
			{.id = "top_bar_time",
			 .style = world_sim::text(
				 theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fsMd, .color = tokens::color::dataBright}
			 )}
		);
		sitka::Ref<sitka::Rectangle> pill = centre.addChild<sitka::Rectangle>({
			.id = "top_bar_speed",
			.margin = {0.0F, 0.0F, 0.0F, theme.get(tokens::spacing::space3) - theme.get(tokens::spacing::space2)},
			.layout = {.display = sitka::Display::Flex, .gap = kSpeedSpacing, .padding = kPillPadding, .alignItems = sitka::AlignItems::Center},
			.style = {
				.backgroundColor = theme.get(tokens::color::bgInset),
				.borderColor = theme.get(tokens::color::lineEdge),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rMd)
			},
		});
		const auto			   speedButton = [&](const char* id, const char* icon, ecs::GameSpeed speed) {
			return pill.addChild<SpeedButton>({.id = id, .icon = icon, .onPress = [this, speed]() { pressSpeed(speed); }});
		};
		pauseButton = speedButton("top_bar_pause", "pause", ecs::GameSpeed::Paused);
		normalButton = speedButton("top_bar_speed1", "play", ecs::GameSpeed::Normal);
		fastButton = speedButton("top_bar_speed2", "fast_forward", ecs::GameSpeed::Fast);
		veryFastButton = speedButton("top_bar_speed3", "very_fast", ecs::GameSpeed::VeryFast);

		const float			   overhang = theme.get(tokens::spacing::space1); // the badge past the bell's right edge
		sitka::Ref<sitka::Component> right = addChild<sitka::Component>({
			.size = {0.0F, sitka::kAuto},
			.layout = {
				.display = sitka::Display::Flex,
				.gap = theme.get(tokens::spacing::space3) - overhang,
				.alignItems = sitka::AlignItems::Center,
				.justifyContent = sitka::JustifyContent::End,
				.flexGrow = 1.0F
			},
		});
		// The bell, with room above and right for its badge over its top-right corner. No alert history
		// exists yet, so a press on it does nothing.
		const float			   rise = theme.get(tokens::spacing::space2);
		sitka::Ref<sitka::Component> bell =
			right.addChild<sitka::Component>({.size = {kBellSize + overhang, kBellSize + (rise * 2.0F)}, .isolation = true});
		bell.addChild<sitka::Button>({
			.id = "top_bar_alerts",
			.position = {0.0F, rise},
			.size = {kBellSize, kBellSize},
			.style = {.borderRadius = theme.get(tokens::radius::rSm), .color = theme.get(tokens::color::statusWarn)},
			.icon = "alert",
			.variant = sitka::ButtonVariant::Ghost,
		});
		alertBadge = bell.addChild<sitka::Badge>({
			.id = "top_bar_alert_count",
			.visible = false,
			.layout = {.position = sitka::Position::Absolute, .inset = {.top = 0.0F, .right = 0.0F}},
			.pointerEvents = sitka::PointerEvents::None,
			.tone = sitka::Tone::Danger,
		});
		right.addChild<sitka::Button>({
			.id = "top_bar_menu",
			.size = {kMenuWidth, kMenuHeight},
			.label = "Menu",
			.variant = sitka::ButtonVariant::Secondary,
			.onPress = [this]() {
				if (onMenuClick) {
					onMenuClick();
				}
			},
		});

		showSpeed(ecs::GameSpeed::Normal);
	}

	void TopBar::render() {
		cedar::Color top = getStyle().backgroundColor.value_or(cedar::Color::transparent());
		top.a *= opacity();
		cedar::Color foot = top;
		foot.a *= kFootAlpha;
		cedar::Primitives::drawRect({
			.bounds = {0.0F, 0.0F, size.x, size.y},
			.style = {.fill = top, .gradient = cedar::LinearGradient{.from = top, .to = foot}},
			.id = getId().empty() ? nullptr : getId().c_str(),
			.key = drawKey(),
		});
	}

	void TopBar::updateData(const TimeModel& timeModel, int survivorCount) {
		if (day.get() == nullptr) {
			return;
		}
		const auto& time = timeModel.data();
		day.get()->setText(std::format("Day {}", time.day));
		season.get()->setText(time.season);
		clock.get()->setText(std::format("{:02}:{:02}", time.hour, time.minute));
		survivors.get()->setText(std::format("{} {}", survivorCount, survivorCount == 1 ? "survivor" : "survivors"));
		sol.get()->setText(std::format("Sol {}", time.day));
		showSpeed(time.speed);
	}

	void TopBar::setAlertCount(std::size_t count) {
		if (sitka::Badge* badge = alertBadge.get()) {
			badge->setVisible(count > 0);
			if (count > 0) {
				badge->setLabel(std::to_string(count));
			}
		}
	}

	void TopBar::pressSpeed(ecs::GameSpeed speed) {
		if (speed == ecs::GameSpeed::Paused) {
			if (onPause) {
				onPause();
			}
		} else if (onSpeedChange) {
			onSpeedChange(speed);
		}
	}

	void TopBar::showSpeed(ecs::GameSpeed speed) {
		const auto mark = [](const sitka::Ref<SpeedButton>& button, bool current) {
			if (SpeedButton* shown = button.get()) {
				shown->setCurrent(current);
			}
		};
		mark(pauseButton, speed == ecs::GameSpeed::Paused);
		mark(normalButton, speed == ecs::GameSpeed::Normal);
		mark(fastButton, speed == ecs::GameSpeed::Fast);
		mark(veryFastButton, speed == ecs::GameSpeed::VeryFast);
	}

} // namespace world_sim
