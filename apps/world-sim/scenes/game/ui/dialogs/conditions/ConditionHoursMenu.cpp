#include "ConditionHoursMenu.h"

#include "scenes/game/ui/dialogs/ConditionsModel.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/theme/Tokens.h>

#include <cmath>

namespace world_sim {

	namespace {

		constexpr float kPad = 12.0F;
		constexpr float kRowGap = 12.0F;
		constexpr float kColumnGap = 14.0F; // the thumb runs half its width past the track's ends
		constexpr float kLabelWidth = 34.0F;
		constexpr float kSliderWidth = 220.0F;
		constexpr float kHourWidth = 40.0F;

		int hourOf(const sitka::Ref<sitka::Slider>& slider) {
			return static_cast<int>(std::lround(slider.get()->getValue()));
		}

	} // namespace

	ConditionHoursMenu::ConditionHoursMenu(const Args& args)
		: hoursInDay(args.hoursInDay),
		  startFrom(args.from),
		  startTo(args.to),
		  onChange(args.onChange) {}

	sitka::Ref<ConditionHoursMenu> ConditionHoursMenu::open(sitka::Component& opener, const Args& args, int player) {
		sitka::Ref<ConditionHoursMenu> menu =
			opener.openOverlay<ConditionHoursMenu>(args, {.kind = sitka::OverlayKind::Menu, .player = player});
		if (ConditionHoursMenu* shown = menu.get()) {
			shown->fromHour.slider.get()->focus(player);
		}
		return menu;
	}

	sitka::StyleId ConditionHoursMenu::themeStyle() const {
		return sitka::styles::overlay.theme;
	}

	void ConditionHoursMenu::onMount() {
		setLayout(
			{.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kRowGap, .padding = kPad}
		);
		fromHour = addHour("condition_from_hour", "From", startFrom);
		toHour = addHour("condition_to_hour", "To", startTo);
		show(startFrom, startTo);
	}

	ConditionHoursMenu::Hour ConditionHoursMenu::addHour(const char* id, const char* label, int value) {
		const sitka::Style			 style = world_sim::text(getContext()->getTheme(), {.size = tokens::fontSize::fsBase});
		sitka::Ref<sitka::Component> row = addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .gap = kColumnGap, .alignItems = sitka::AlignItems::Center}}
		);
		row.addChild<sitka::Text>({.size = {kLabelWidth, sitka::kAuto}, .style = style, .text = label});
		Hour hour;
		hour.slider = row.addChild<sitka::Slider>({
			.id = id,
			.size = {kSliderWidth, sitka::kAuto},
			.min = 0.0F,
			.max = static_cast<float>(hoursInDay - 1),
			.step = 1.0F,
			.value = static_cast<float>(value),
			.onChange = [this](float /*hour*/) { changed(); },
		});
		hour.text = row.addChild<sitka::Text>({.size = {kHourWidth, sitka::kAuto}, .style = style});
		return hour;
	}

	void ConditionHoursMenu::changed() {
		onChange(hourOf(fromHour.slider), hourOf(toHour.slider));
	}

	void ConditionHoursMenu::show(int from, int to) {
		fromHour.slider.get()->setValue(static_cast<float>(from));
		fromHour.text.get()->setText(ConditionsModel::clockOf(from));
		toHour.slider.get()->setValue(static_cast<float>(to));
		toHour.text.get()->setText(ConditionsModel::clockOf(to));
	}

} // namespace world_sim
