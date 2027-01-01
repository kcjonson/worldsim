#include "TaskListView.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"
#include "scenes/game/ui/views/SectionHeader.h"
#include "scenes/game/ui/views/StatusTextLine.h"
#include "scenes/shared/SalalUi.h"

#include <ecs/components/Action.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/DecisionTrace.h>
#include <ecs/components/HeldControl.h>
#include <ecs/components/Task.h>

#include <assets/PriorityConfig.h>
#include <sitka/Context.h>
#include <sitka/components/Button.h>

#include <array>
#include <cassert>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		constexpr float kPadding = 10.0F;
		constexpr float kTitleFontSize = 14.0F;
		constexpr float kLineSpacing = 3.0F;
		constexpr float kSectionSpacing = 8.0F;
		constexpr float kCloseButtonSize = 16.0F;
		constexpr float kScrollbarReserve = 10.0F;
		constexpr const char* kCurrentActionKey = "current_action";

		// One line of the trace: a section header, or a status line. A key always names the same kind.
		struct Line {
			std::string		   key;
			std::string		   text;
			LineStatus		   status = LineStatus::Available;
			sitka::DimensionToken fontSize = tokens::fontSize::fsXs;
			float			   margin = kLineSpacing * 0.5F;
			bool			   header = false;
		};

		LineStatus lineStatusOf(ecs::OptionStatus status) {
			switch (status) {
				case ecs::OptionStatus::Selected:
					return LineStatus::Active;
				case ecs::OptionStatus::Available:
					return LineStatus::Available;
				case ecs::OptionStatus::NoSource:
				case ecs::OptionStatus::NoRoom:
				case ecs::OptionStatus::NoRowApplies:
				case ecs::OptionStatus::Reserved:
					return LineStatus::Blocked;
				case ecs::OptionStatus::Regrowing:
					return LineStatus::Pending;
				case ecs::OptionStatus::Satisfied:
					return LineStatus::Idle;
			}
			return LineStatus::Available;
		}

		// Each rung's label in the task queue, by its ladder name; a rung with none shows its name.
		std::string_view rungLabel(std::string_view rung) {
			static constexpr std::array<std::pair<std::string_view, std::string_view>, 10> kLabels = {{
				{"survival", "Survival"},
				{"critical_need", "Critical need"},
				{"low_mood", "Low mood"},
				{"player_order", "Player order"},
				{"urgent_need", "Urgent need"},
				{"own_unfinished_work", "Own unfinished work"},
				{"committed_work", "Work order"},
				{"ordinary_need", "Need"},
				{"opportunistic_work", "Opportunistic"},
				{"idle", "Idle"},
			}};
			for (const auto& [name, label] : kLabels) {
				if (name == rung) {
					return label;
				}
			}
			return rung;
		}

		// The label of the option's rung. The list is already in ladder order, so the rung's position is not shown.
		std::string rungText(uint8_t tier) {
			const std::vector<std::string>& rungs = assets::PriorityConfig::Get().rungs();
			assert(tier < rungs.size() && "a traced option's tier is a position in the loaded ladder");
			return std::string(rungLabel(rungs[tier]));
		}

		// The terms of the option's score: distance, skill, the player's priority, his mark, and the in-progress margin,
		// then those only stocking work has, each where it counts for something.
		std::string scorePartsText(const ecs::EvaluatedOption& option) {
			std::string text = std::format(
				"  dist {}, skill {}, priority {}, mark {}, hys {}",
				static_cast<int>(option.distanceFactor),
				option.skillBonus,
				static_cast<int>(option.workPriorityBonus),
				option.markBonus,
				option.hysteresisBonus
			);
			const std::array<std::pair<std::string_view, int>, 5> stocking = {{
				{"level", option.storagePriorityBias},
				{"minimum", static_cast<int>(option.belowMinimumBonus)},
				{"cut for it", option.boundGoodsBonus},
				{"same goods", option.sameGoodsBonus},
				{"waiting", static_cast<int>(option.waitingBonus)},
			}};
			for (const auto& [name, points] : stocking) {
				if (points != 0) {
					text += std::format(", {} {}", name, points);
				}
			}
			return text;
		}

		Line header(std::string key, std::string text) {
			return {
				.key = std::move(key),
				.text = std::move(text),
				.fontSize = tokens::fontSize::fsSm,
				.margin = kSectionSpacing * 0.5F,
				.header = true
			};
		}

		Line status(std::string key, std::string text, LineStatus lineStatus) {
			return {.key = std::move(key), .text = std::move(text), .status = lineStatus};
		}

		// What he does now, with how far along it is; none for a colonist without an Action.
		std::optional<Line> currentActionLine(const ecs::World& world, ecs::EntityID colonistId) {
			const auto* action = world.getComponent<ecs::Action>(colonistId);
			if (action == nullptr) {
				return std::nullopt;
			}
			if (!action->isActive() || ecs::shownAsControlled(world, colonistId)) {
				return status(kCurrentActionKey, "Idle", LineStatus::Idle);
			}
			const float progress = adapters::actionProgress(world, colonistId, *action);
			return status(
				kCurrentActionKey,
				progress >= 0.0F ? std::format("{} ({}%)", action->values->label, static_cast<int>(progress * 100.0F)) : action->values->label,
				LineStatus::Pending
			);
		}

		std::vector<Line> linesOf(const ecs::World& world, ecs::EntityID colonistId) {
			// Taking control ends his task and empties his trace. Taken in a pause, that waits, and he is shown without them
			// already.
			const bool				  controlled = ecs::shownAsControlled(world, colonistId);
			std::vector<Line>		  lines;
			const ecs::DecisionTrace* trace = controlled ? nullptr : world.getComponent<ecs::DecisionTrace>(colonistId);
			if (const ecs::EvaluatedOption* selected = trace != nullptr ? trace->getSelected() : nullptr) {
				lines.push_back(status("selection_summary", "Selected: " + ecs::describeOption(world, *selected), LineStatus::Active));
			}

			lines.push_back(header("current_header", "Current"));
			if (const auto* task = world.getComponent<ecs::Task>(colonistId)) {
				const std::string text = controlled ? std::string() : adapters::taskText(world, colonistId, *task);
				lines.push_back(
					task->isActive() && !controlled ? status("current_task", text, LineStatus::Active)
					: !text.empty()	 ? status("current_task", text, LineStatus::Idle)
									 : status("current_task", "(No active task)", LineStatus::Idle)
				);
			}
			if (std::optional<Line> action = currentActionLine(world, colonistId)) {
				lines.push_back(std::move(*action));
			}

			lines.push_back(header("queue_header", "Task Queue"));
			if (trace != nullptr) {
				std::unordered_set<std::string> seen;
				for (const ecs::EvaluatedOption& option : trace->options) {
					if (option.status == ecs::OptionStatus::Satisfied) {
						continue;
					}
					// The option's identity, so a row keeps its component while the queue reorders; a repeat
					// takes its position too.
					std::string key = std::format("queue_{}_{}", static_cast<int>(option.needSlot), option.tiebreakId);
					if (!seen.insert(key).second) {
						key += std::format("_{}", lines.size());
					}
					const std::string reason = ecs::describeOption(world, option);
					lines.push_back(status(
						key,
						std::format("[{}] {} - score {}", rungText(option.tier), reason, static_cast<int>(option.score)),
						lineStatusOf(option.status)
					));
					lines.push_back({
						.key = key + "_detail",
						.text = scorePartsText(option),
						.status = LineStatus::Idle,
						.fontSize = tokens::fontSize::fs2xs,
						.margin = kLineSpacing * 0.25F,
					});
				}
			}
			return lines;
		}

	} // namespace

	TaskListView::TaskListView(const Args& args)
		: onClose(args.onClose),
		  givenMaxSize(args.maxSize) {}

	void TaskListView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		if (getSizeSpec().width.isAuto()) {
			setSize({kWidth, getSizeSpec().height});
		}
		if (givenMaxSize.height.isAuto()) {
			setMaxSize({givenMaxSize.width, kMaxHeight});
		}
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = kLineSpacing;
		column.padding = kPadding;
		setLayout(column);
		setStyle(
			sitka::Style{
				.backgroundColor = theme.get(tokens::color::bgPanelRaised),
				.borderColor = theme.get(tokens::color::lineEdge),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rMd),
			}
				.extend(getDeclaredStyle())
		);

		sitka::Ref<sitka::Component> top = addChild<sitka::Component>({
			.layout = {.display = sitka::Display::Flex, .gap = kPadding, .alignItems = sitka::AlignItems::Center, .flexShrink = 0.0F},
		});
		sitka::Style			   titleStyle = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textBright});
		titleStyle.fontSize = kTitleFontSize;
		title = top.addChild<sitka::Text>({.id = "task_list_title", .layout = {.flexGrow = 1.0F}, .style = titleStyle, .text = "Task Queue"});
		top.addChild<sitka::Button>({
			.id = "task_list_close",
			.size = {kCloseButtonSize, kCloseButtonSize},
			.style =
				{.backgroundColor = theme.get(tokens::color::bgInset),
				 .borderColor = theme.get(tokens::color::lineEdge),
				 .borderWidth = theme.get(tokens::border::bw),
				 .borderRadius = theme.get(tokens::radius::rSm),
				 .color = theme.get(tokens::color::textDim)},
			.icon = "close",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this]() {
				if (onClose) {
					onClose();
				}
			},
		});
		list = addChild<sitka::Component>({
			.id = "task_list_content",
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {0.0F, kScrollbarReserve, 0.0F, 0.0F}},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
	}

	void TaskListView::update(const ecs::World& world, ecs::EntityID colonistId) {
		float traceTime = -1.0F;
		if (const auto* trace = world.getComponent<ecs::DecisionTrace>(colonistId)) {
			traceTime = trace->lastEvaluationTime;
		}
		const bool controlled = ecs::shownAsControlled(world, colonistId);
		if (built && lastColonistId == colonistId && controlled == lastControlled && traceTime <= lastEvaluationTime) {
			const std::optional<Line> action = currentActionLine(world, colonistId);
			if (StatusTextLine* shown = actionLine.get(); shown != nullptr && action.has_value()) {
				shown->setStatus(action->status, action->text);
			}
			return;
		}
		lastColonistId = colonistId;
		lastControlled = controlled;
		lastEvaluationTime = traceTime;
		built = true;
		rebuild(world, colonistId);
	}

	void TaskListView::rebuild(const ecs::World& world, ecs::EntityID colonistId) {
		sitka::Component* column = list.get();
		if (column == nullptr) {
			return;
		}
		const auto* colonist = world.getComponent<ecs::Colonist>(colonistId);
		title.get()->setText(colonist != nullptr ? colonist->name + " - Tasks" : "Task Queue");
		column->reconcileChildren(
			linesOf(world, colonistId),
			[](const Line& line) { return line.key; },
			[this, column](const Line& line) -> sitka::Ref<sitka::Component> {
				if (line.header) {
					return column->addChild<SectionHeader>(
						{.id = line.key, .margin = {line.margin, 0.0F}, .text = line.text, .fontSize = line.fontSize}
					);
				}
				const sitka::Ref<StatusTextLine> added = column->addChild<StatusTextLine>({
					.id = line.key,
					.margin = {line.margin, 0.0F},
					.text = line.text,
					.status = line.status,
					.fontSize = line.fontSize,
					.wrap = true,
				});
				if (line.key == kCurrentActionKey) {
					actionLine = added;
				}
				return added;
			},
			[](sitka::Component& shown, const Line& line) {
				if (line.header) {
					static_cast<SectionHeader&>(shown).setText(line.text);
				} else {
					static_cast<StatusTextLine&>(shown).setStatus(line.status, line.text);
				}
			}
		);
	}

} // namespace world_sim
