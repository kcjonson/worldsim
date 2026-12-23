#include "WorkRowNumbers.h"

#include "WorkSparkline.h"
#include "scenes/shared/SalalUi.h"

#include <ecs/ThoughtTypes.h>

#include <sitka/Context.h>

#include <nlohmann/json.hpp>

#include <array>
#include <format>
#include <string>
#include <utility>

namespace world_sim {

	namespace {

		struct NumberColumn {
			const char* head;
			float		width;
			bool		right; // aligned, as numbers are
		};
		constexpr NumberColumn kOpen{"Open", 44.0F, true};
		constexpr NumberColumn kDone{"Done/day", 64.0F, true};
		constexpr NumberColumn kTrend{"Trend", 68.0F, true};
		constexpr NumberColumn kAllowed{"Allowed", 52.0F, true};
		constexpr NumberColumn kIdle{"Idle", 32.0F, true};
		constexpr NumberColumn kStatus{"Status", 164.0F, false};
		constexpr std::array   kColumns{kOpen, kDone, kTrend, kAllowed, kIdle, kStatus};
		static_assert([] {
			float width = 0.0F;
			for (const NumberColumn& column : kColumns) {
				width += column.width;
			}
			return width;
		}() == WorkRowNumbers::kWidth);

		constexpr float kLeftPad = 12.0F; // of a column whose text starts at its left, from the number before it
		constexpr float kSparkHeight = 16.0F;

		// One with a hover takes the pointer over all of it, not on its text alone.
		sitka::Ref<sitka::Component> addColumn(sitka::Component& row, const NumberColumn& column, bool hovers = false) {
			return row.addChild<sitka::Component>({
				.size = {column.width, sitka::percent(100.0F)},
				.layout =
					{.display = sitka::Display::Flex,
					 .padding = {0.0F, 0.0F, 0.0F, column.right ? 0.0F : kLeftPad},
					 .alignItems = sitka::AlignItems::Center,
					 .justifyContent = column.right ? sitka::JustifyContent::End : sitka::JustifyContent::Start,
					 .flexShrink = 0.0F},
				.pointerEvents = hovers ? sitka::PointerEvents::Auto : sitka::PointerEvents::Passthrough,
			});
		}

	} // namespace

	WorkRowNumbers::WorkRowNumbers(const Args& args)
		: statusHover(args.statusHover),
		  idleHover(args.idleHover) {}

	void WorkRowNumbers::addHeads(sitka::Component& row) {
		const sitka::Theme& theme = row.getContext()->getTheme();
		for (const NumberColumn& column : kColumns) {
			addColumn(row, column).addChild<sitka::Text>({
				.style = world_sim::text(
					theme,
					{.family = sitka::tokens::font::family::display, .size = tokens::fontSize::fsXs, .color = tokens::color::textDim}
				),
				.text = column.head,
			});
		}
	}

	void WorkRowNumbers::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		line = getLayout();
		line.display = sitka::Display::Flex;
		setLayout(line);
		const auto number = [&](sitka::Ref<sitka::Component> column) {
			return column.addChild<sitka::Text>(
				{.style = world_sim::text(theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fsSm})}
			);
		};
		open = number(addColumn(*this, kOpen));
		done = number(addColumn(*this, kDone));
		trend = addColumn(*this, kTrend).addChild<WorkSparkline>({.size = {kTrend.width - kLeftPad, kSparkHeight}});
		allowed = number(addColumn(*this, kAllowed));
		idleBox = addColumn(*this, kIdle, true);
		idle = number(idleBox);
		statusBox = addColumn(*this, kStatus, true);
		status = statusBox.addChild<sitka::Text>({.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm})});
		alarm = statusBox.addChild<sitka::Badge>({.visible = false, .tone = sitka::Tone::Danger});
	}

	void WorkRowNumbers::describe(nlohmann::json& node) const {
		Component::describe(node);
		if (shown.has_value()) {
			node["open"] = shown->open;
			node["done"] = done.get()->getText();
			node["allowed"] = shown->allowed;
			node["idle"] = shown->idle;
			node["status"] = shown->status;
			// As it is written, which may be cut short.
			node["statusShown"] = alarm.get()->isShown() ? shown->status : status.get()->getText();
			node["columnsDrawn"] = columnsDrawn;
		}
	}

	void WorkRowNumbers::show(const WorkPrioritiesModel::Numbers& value) {
		const auto differs = [&](auto... fields) {
			return !shown.has_value() || ((shown.value().*fields != value.*fields) || ...);
		};
		const auto draws = [&](bool changed) {
			columnsDrawn += changed ? 1U : 0U;
			return changed;
		};
		// With nothing open it doesn't matter who may do it.
		const bool wanted = value.open > 0;
		const bool wantedAnew = !shown.has_value() || (shown->open > 0) != wanted;
		using Numbers = WorkPrioritiesModel::Numbers;
		const sitka::Theme& theme = getContext()->getTheme();
		// None is dim, so what there is stands out down a column.
		const auto put = [&](sitka::Ref<sitka::Text> text, std::string words, bool some) {
			sitka::Style style = text.get()->getDeclaredStyle();
			style.color = theme.get(some ? tokens::color::textBright : tokens::color::textDisabled);
			text.get()->setStyle(style);
			text.get()->setText(std::move(words));
		};
		if (draws(differs(&Numbers::open))) {
			put(open, std::to_string(value.open), value.open > 0);
		}
		if (draws(differs(&Numbers::doneTenths))) {
			put(done, std::format("{}.{} h", value.doneTenths / 10, value.doneTenths % 10), value.doneTenths > 0);
		}
		if (draws(differs(&Numbers::trend))) {
			trend.get()->setTrend(value.trend);
		}
		if (draws(wantedAnew || differs(&Numbers::allowed))) {
			put(allowed, std::to_string(value.allowed), wanted && value.allowed > 0);
		}
		if (draws(wantedAnew || differs(&Numbers::idle))) {
			put(idle, std::to_string(value.idle), wanted && value.idle > 0);
			idleBox.get()->setTooltip(value.idle > 0 ? idleHover : TooltipOpener{});
		}
		const bool restated = draws(differs(&Numbers::held, &Numbers::status, &Numbers::tone));
		shown = value;
		if (restated) {
			showStatus();
		}
	}

	void WorkRowNumbers::showStatus() {
		const sitka::Theme& theme = getContext()->getTheme();
		using Tone = WorkPrioritiesModel::Tone;
		// The row's own mistake; one in the rows under it names them, which is long for a badge.
		const bool loud = shown->tone == Tone::Critical;
		status.get()->setVisible(!loud && !shown->status.empty());
		alarm.get()->setVisible(loud);
		statusBox.get()->setTooltip(shown->held ? statusHover : TooltipOpener{});
		if (loud) {
			alarm.get()->setLabel(shown->status);
			return;
		}
		sitka::Style style = status.get()->getDeclaredStyle();
		style.color = theme.get(
			shown->tone == Tone::CriticalUnder ? tokens::color::statusCrit
			: shown->tone == Tone::Warning	   ? tokens::color::statusWarn
											   : tokens::color::textDim
		);
		status.get()->setStyle(style);
		// One that names more than there is room for ends in an ellipsis; its hover has all of it.
		status.get()->setText(shown->status);
		const float room = kStatus.width - kLeftPad;
		for (std::size_t length = shown->status.size(); length > 1 && status.get()->measureExtent().size.x > room; --length) {
			status.get()->setText(ecs::shortenSubjectName(shown->status, length - 1) + "...");
		}
	}

} // namespace world_sim
