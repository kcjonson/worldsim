#include "ResourcesPanel.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Button.h>
#include <sitka/components/ListRow.h>

#include <string>

namespace world_sim {

	namespace {
		constexpr float kHeaderHeight = 28.0F;
		constexpr float kMaxExpandedHeight = 240.0F; // header and content
		constexpr float kRowHeight = 24.0F;
		constexpr float kChevronSize = 12.0F;
		constexpr float kChevronRightPadding = 8.0F;
		constexpr float kScrollbarReserve = 16.0F; // so a count never sits under the scrollbar
	} // namespace

	ResourcesPanel::ResourcesPanel(const Args& args)
		: onToggle(args.onToggle) {}

	void ResourcesPanel::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		const float		 inset = theme.get(tokens::spacing::space2);
		if (getSizeSpec().width.isAuto()) {
			setSize({kWidth, getSizeSpec().height});
		}
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		setLayout(column);

		sitka::Ref<sitka::Button> header = addChild<sitka::Button>({
			.id = "resources_header",
			.size = {sitka::percent(100.0F), kHeaderHeight},
			.label = "Storage",
			.variant = sitka::ButtonVariant::Secondary,
			.onPress = [this]() { toggle(); },
		});
		chevron = header.addChild<sitka::Icon>({
			.id = "resources_chevron",
			.size = {kChevronSize, kChevronSize},
			.layout =
				{.position = sitka::Position::Absolute,
				 .inset = {.top = (kHeaderHeight - kChevronSize) * 0.5F, .right = kChevronRightPadding}},
			.style = {.color = theme.get(tokens::color::textBright)},
			.name = "chevron_down",
		});

		content = addChild<sitka::Rectangle>({
			.id = "resources_content",
			.visible = false,
			.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .padding = inset},
			.style = {
				.backgroundColor = theme.get(tokens::color::bgPanel),
				.borderColor = theme.get(tokens::color::lineEdge),
				.borderWidth = theme.get(tokens::border::bw),
				.borderRadius = theme.get(tokens::radius::rMd)
			},
		});
		emptyMessage = content.addChild<sitka::Text>({
			.id = "resources_empty_msg",
			.size = {sitka::percent(100.0F), sitka::kAuto},
			.style = world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim}),
			.text = "No stockpiles built. Create one to track colony resources.",
			.wrap = true,
		});
		list = content.addChild<sitka::Component>({
			.id = "resources_scroll",
			.maxSize = {sitka::kAuto, kMaxExpandedHeight - kHeaderHeight - (inset * 2.0F)},
			.layout =
				{.display = sitka::Display::Flex,
				 .flexDirection = sitka::FlexDirection::Column,
				 .padding = {0.0F, kScrollbarReserve, 0.0F, 0.0F}},
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
		show();
	}

	void ResourcesPanel::setResources(const std::vector<adapters::ResourceRowData>& value, std::size_t containers) {
		rows = value;
		containerCount = containers;
		if (sitka::Component* column = list.get()) {
			column->reconcileChildren(
				rows,
				[](const adapters::ResourceRowData& row) { return row.key; },
				[&](const adapters::ResourceRowData& row) -> sitka::Ref<sitka::Component> {
					return column->addChild<sitka::ListRow>({
						.id = "resource_row_" + row.key,
						.size = {sitka::kAuto, kRowHeight},
						.label = row.displayName,
						.trailing = std::to_string(row.count),
					});
				},
				[](sitka::Component& shown, const adapters::ResourceRowData& row) {
					auto& listRow = static_cast<sitka::ListRow&>(shown);
					listRow.setLabel(row.displayName);
					listRow.setTrailing(std::to_string(row.count));
				}
			);
		}
		show();
	}

	void ResourcesPanel::toggle() {
		expanded = !expanded;
		show();
		if (onToggle) {
			onToggle();
		}
	}

	void ResourcesPanel::show() {
		if (content.get() == nullptr) {
			return;
		}
		const bool noContainers = containerCount == 0;
		content.get()->setVisible(expanded && (noContainers || !rows.empty()));
		emptyMessage.get()->setVisible(noContainers);
		list.get()->setVisible(!rows.empty());
		// Up while expanded, a press collapses it; down while collapsed.
		chevron.get()->setName(expanded ? "chevron_up" : "chevron_down");
	}

} // namespace world_sim
