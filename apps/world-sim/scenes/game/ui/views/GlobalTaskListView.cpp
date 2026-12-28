#include "GlobalTaskListView.h"

#include "scenes/game/ui/components/GlobalTaskRow.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>

#include <format>
#include <string>

namespace world_sim {

	namespace {
		constexpr float kHeaderHeight = 28.0F;
		constexpr float kExpandedHeight = 320.0F; // header and content
		constexpr float kPadding = 8.0F;
		constexpr float kChevronSize = 12.0F;
		constexpr float kChevronRightPadding = 8.0F;
		constexpr float kScrollbarReserve = 16.0F;
	} // namespace

	void GlobalTaskListView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		if (getSizeSpec().width.isAuto()) {
			setSize({kWidth, getSizeSpec().height});
		}
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		setLayout(column);

		header = addChild<sitka::Button>({
			.id = "tasks_header",
			.size = {sitka::percent(100.0F), kHeaderHeight},
			.layout = {.flexShrink = 0.0F},
			.label = "Tasks (0)",
			.variant = sitka::ButtonVariant::Secondary,
			.onPress = [this]() { toggle(); },
		});
		chevron = header.addChild<sitka::Icon>({
			.id = "tasks_chevron",
			.size = {kChevronSize, kChevronSize},
			.layout =
				{.position = sitka::Position::Absolute,
				 .inset = {.top = (kHeaderHeight - kChevronSize) * 0.5F, .right = kChevronRightPadding}},
			.style = {.color = theme.get(tokens::color::textBright)},
			.name = "chevron_down",
		});

		// The box keeps its height while the list is short or empty, unless the view is given less; the list scrolls inside it.
		content = addChild<sitka::Rectangle>({
			.id = "tasks_content",
			.visible = false,
			.size = {sitka::percent(100.0F), kExpandedHeight - kHeaderHeight},
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .padding = kPadding},
			.style = {
				.backgroundColor = theme.get(tokens::color::bgPanel),
				.borderColor = theme.get(tokens::color::lineEdge),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rMd)
			},
		});
		list = content.addChild<sitka::Component>({
			.id = "tasks_scroll",
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {0.0F, kScrollbarReserve, 0.0F, 0.0F},
				 .flexGrow = 1.0F},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
		show();
	}

	void GlobalTaskListView::setTaskCount(std::size_t count) {
		if (taskCount != count) {
			taskCount = count;
			show();
		}
	}

	void GlobalTaskListView::setTasks(const std::vector<adapters::GlobalTaskDisplayData>& tasks) {
		setTaskCount(tasks.size());
		sitka::Component* column = list.get();
		if (column == nullptr) {
			return;
		}
		column->reconcileChildren(
			tasks,
			[](const adapters::GlobalTaskDisplayData& task) { return std::to_string(task.id); },
			[column](const adapters::GlobalTaskDisplayData& task) -> sitka::Ref<sitka::Component> {
				return column->addChild<GlobalTaskRow>({.id = std::format("task_row_{}", task.id), .task = task});
			},
			[](sitka::Component& shown, const adapters::GlobalTaskDisplayData& task) { static_cast<GlobalTaskRow&>(shown).setTaskData(task); }
		);
	}

	void GlobalTaskListView::toggle() {
		expanded = !expanded;
		show();
	}

	void GlobalTaskListView::show() {
		if (content.get() == nullptr) {
			return;
		}
		header.get()->setLabel(std::format("Tasks ({})", taskCount));
		content.get()->setVisible(expanded);
		// Up while expanded, a press collapses it; down while collapsed.
		chevron.get()->setName(expanded ? "chevron_up" : "chevron_down");
	}

} // namespace world_sim
