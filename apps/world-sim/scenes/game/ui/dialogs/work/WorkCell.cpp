#include "WorkCell.h"

#include "WorkLevelStrip.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>

#include <nlohmann/json.hpp>

#include <string>

namespace world_sim {

	namespace {

		using Mark = WorkPrioritiesModel::Mark;

		constexpr float kIconSize = 14.0F;
		constexpr float kSkillInset = 5.0F;

		sitka::Style settingText(const sitka::Theme& theme, sitka::DimensionToken size, cedar::Color color) {
			return world_sim::text(theme, {.family = sitka::tokens::font::family::mono, .size = size}).extend({.color = color});
		}

	} // namespace

	WorkCell::WorkCell(const Args& args)
		: onPress(args.onPress),
		  onLevel(args.onLevel) {}

	void WorkCell::onMount() {
		sitka::Layout centred = getLayout();
		centred.display = sitka::Display::Flex;
		centred.alignItems = sitka::AlignItems::Center;
		centred.justifyContent = sitka::JustifyContent::Center;
		setLayout(centred);
		Control::onMount();
		icon = addChild<sitka::Icon>({.size = {kIconSize, kIconSize}, .name = "check"});
		setting = addChild<sitka::Text>({});
		skillPlace = addChild<sitka::Component>({
			.layout = {
				.display = sitka::Display::Flex,
				.alignItems = sitka::AlignItems::Center,
				.position = sitka::Position::Absolute,
				.inset = {.top = 0.0F, .right = kSkillInset, .bottom = 0.0F},
			},
		});
		skill = skillPlace.addChild<sitka::Text>({});
	}

	void WorkCell::describe(nlohmann::json& node) const {
		Control::describe(node);
		if (cell.has_value()) {
			node["value"] = cell->mark == Mark::On		? "on"
							: cell->mark == Mark::Off	? "off"
							: cell->mark == Mark::Mixed ? "mixed"
														: std::to_string(cell->level);
			node["dimmed"] = cell->dimmed;
		}
	}

	void WorkCell::show(const WorkPrioritiesModel::Cell& value, WorkPrioritiesModel::Mode shownMode) {
		if (cell == value && mode == shownMode) {
			return;
		}
		cell = value;
		mode = shownMode;
		setOverlayTrigger(mode == WorkPrioritiesModel::Mode::Detailed);

		const sitka::Theme& theme = getContext()->getTheme();
		const bool off = value.mark == Mark::Off;
		// Without a tool its fill all but goes, and what it holds is a step or two darker: still to be read, and dimmer than the
		// same beside it.
		cedar::Color fill = theme.get(
			off							? tokens::color::bgInset
			: value.mark == Mark::Mixed ? tokens::color::bgHover
										: tokens::color::bgActive
		);
		if (value.dimmed) {
			fill.a *= theme.get(sitka::tokens::state::disabled::opacity);
		}
		const cedar::Color dimText = theme.get(tokens::color::textDim);
		const cedar::Color dimmest = theme.get(tokens::color::textDisabled);
		setStyle({
			.backgroundColor = fill,
			.borderColor = theme.get(tokens::color::lineHairline),
			.borderWidth = theme.get(tokens::border::bw),
			.borderRadius = theme.get(tokens::radius::rXs),
		});
		const bool drawn = value.mark == Mark::On || off;
		icon.get()->setVisible(drawn);
		setting.get()->setVisible(!drawn);
		if (drawn) {
			icon.get()->setName(off ? "close" : "check");
			icon.get()->setStyle(
				{.color = value.dimmed ? (off ? dimmest : dimText) : theme.get(off ? tokens::color::textDim : tokens::color::textBright)}
			);
		} else if (value.mark == Mark::Mixed) {
			setting.get()->setText("~");
			setting.get()->setStyle(settingText(theme, tokens::fontSize::fsMd, value.dimmed ? dimText : theme.get(tokens::color::text)));
		} else {
			setting.get()->setText(std::to_string(value.level));
			setting.get()->setStyle(settingText(theme, tokens::fontSize::fsBase, workLevelColor(theme, value.level, value.dimmed)));
		}
		skillPlace.get()->setVisible(value.skill.has_value());
		skill.get()->setStyle(
			world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = value.dimmed ? tokens::color::textDisabled : tokens::color::textDim})
		);
		if (value.skill.has_value()) {
			skill.get()->setText(std::to_string(*value.skill));
		}
	}

	void WorkCell::setPicking(bool value) {
		setActive(value);
		setOverlayTrigger(!value && mode == WorkPrioritiesModel::Mode::Detailed);
	}

	void WorkCell::handleKey(sitka::KeyEvent& event) {
		if (mode == WorkPrioritiesModel::Mode::Detailed) {
			pickWorkLevel(event, onLevel);
		}
		Control::handleKey(event);
	}

} // namespace world_sim
