#include "ThoughtLogList.h"

#include "scenes/game/ui/dialogs/tabs/MeterDraw.h"

#include <sitka/Context.h>

#include <string>

namespace world_sim {

	namespace {

		// In the order of ThoughtLogFilter.
		const std::vector<std::string> kFilterLabels{"Notable", "All"};

	} // namespace

	void ThoughtLogBlock::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		 column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = theme.get(tokens::spacing::space05);
		setLayout(column);
		whenText = addChild<sitka::Text>({
			.style = world_sim::text(
				theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fs2xs, .color = tokens::color::textFaint}
			),
		});
		summaryText = addChild<sitka::Text>({.style = tabs::labelText(theme), .wrap = true});
		lineText = addChild<sitka::Text>({.style = tabs::mutedText(theme), .wrap = true});
		show();
	}

	void ThoughtLogBlock::setEntry(const ThoughtLogEntry& newEntry) {
		if (newEntry == entry) {
			return;
		}
		entry = newEntry;
		show();
	}

	void ThoughtLogBlock::show() {
		whenText.get()->setText(entry.when);
		summaryText.get()->setText(entry.summary);
		lineText.get()->setVisible(!entry.line.empty());
		lineText.get()->setText(entry.line.empty() ? std::string() : "\"" + entry.line + "\"");
	}

	void ThoughtLogList::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		 column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = theme.get(tokens::spacing::space3);
		setLayout(column);
		filterChoice = addChild<sitka::SegmentedControl>({
			.id = "thought_log_filter",
			.layout = {.flexShrink = 0.0F, .alignSelf = sitka::AlignItems::Start},
			.options = kFilterLabels,
			.controlSize = sitka::ControlSize::Sm,
			.onChange =
				[this](int index) {
					if (onFilter) {
						onFilter(static_cast<ThoughtLogFilter>(index));
					}
				},
		});
		empty = addChild<tabs::EmptyState>({
			.title = "No thoughts yet",
			.subtitle = "What this colonist notices, and how they take it, is kept here.",
		});
		nothingNotable = addChild<tabs::EmptyState>({
			.title = "Nothing notable yet",
			.subtitle = "All shows every thought, the passing ones too.",
		});
		blocks = addChild<sitka::Component>({
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = theme.get(tokens::spacing::space3)},
		});
		olderButton = addChild<sitka::Button>({
			.id = "thought_log_older",
			.layout = {.flexShrink = 0.0F, .alignSelf = sitka::AlignItems::Start},
			.label = "Show older",
			.variant = sitka::ButtonVariant::Ghost,
			.controlSize = sitka::ControlSize::Sm,
			.onPress =
				[this] {
					if (onShowOlder) {
						onShowOlder();
					}
				},
		});
	}

	void ThoughtLogList::show(const ThoughtLogModel& log) {
		if (shown && log.version() == shownVersion) {
			return;
		}
		shown = true;
		shownVersion = log.version();
		const std::vector<ThoughtLogEntry>& entries = log.entries();
		filterChoice.get()->setSelected(static_cast<int>(log.currentFilter()));
		empty.get()->setVisible(!log.hasThoughts());
		nothingNotable.get()->setVisible(log.hasThoughts() && entries.empty());
		blocks.get()->setVisible(!entries.empty());
		olderButton.get()->setVisible(log.hasOlder());
		sitka::Component& column = *blocks.get();
		column.reconcileChildren(
			entries,
			[](const ThoughtLogEntry& entry) { return std::to_string(entry.id); },
			[&column](const ThoughtLogEntry& entry) -> sitka::Ref<sitka::Component> {
				return column.addChild<ThoughtLogBlock>({.id = "thought_log_block", .entry = entry});
			},
			[](sitka::Component& shownBlock, const ThoughtLogEntry& entry) { static_cast<ThoughtLogBlock&>(shownBlock).setEntry(entry); }
		);
	}

} // namespace world_sim
