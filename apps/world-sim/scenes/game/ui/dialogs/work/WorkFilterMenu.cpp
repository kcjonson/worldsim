#include "WorkFilterMenu.h"

#include "scenes/shared/SalalUi.h"

#include <ecs/ThoughtTypes.h>

#include <sitka/Context.h>
#include <sitka/components/Checkbox.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float kPad = 12.0F;
		constexpr float kItemGap = 8.0F;
		constexpr float kMostColonistsHeight = 224.0F; // nine of them; the rest scroll
		constexpr float kScrollbarRoom = 10.0F;
		constexpr float kAroundLabel = 40.0F; // sitka::Button's padding, and the caret with its gap

		const char* const kUnfiltered = "Filter";

	} // namespace

	WorkFilterButton::WorkFilterButton(const Args& args)
		: DropdownButton({.label = kUnfiltered, .controlSize = sitka::ControlSize::Sm}),
		  onOpen(args.onOpen) {}

	void WorkFilterButton::onMount() {
		DropdownButton::onMount();
		sitka::Layout row = getLayout();
		row.justifyContent = sitka::JustifyContent::SpaceBetween;
		setLayout(row);
	}

	void WorkFilterButton::describe(nlohmann::json& node) const {
		DropdownButton::describe(node);
		node["value"] = inForce;
	}

	void WorkFilterButton::showInForce(const std::string& text) {
		if (text == inForce) {
			return;
		}
		inForce = text;
		setStyle(
			inForce.empty() ? sitka::Style{} : sitka::Style{.borderColor = getContext()->getTheme().get(tokens::color::accent)}
		);
		const std::string  whole = inForce.empty() ? kUnfiltered : inForce;
		const auto&		   written = static_cast<const sitka::Text&>(*getContext()->find(getChildren().front()));
		const float		   room = getSizeSpec().width.value - kAroundLabel;
		setLabel(whole);
		for (std::size_t length = whole.size(); length > 1 && written.measureExtent().size.x > room; --length) {
			setLabel(ecs::shortenSubjectName(whole, length - 1) + "...");
		}
		cut = written.getText() != whole;
	}

	WorkFilterMenu::WorkFilterMenu(const Args& args)
		: filter(args.filter),
		  colonists(args.colonists),
		  onChange(args.onChange) {}

	sitka::Ref<WorkFilterMenu> WorkFilterMenu::open(sitka::Component& opener, const Args& args, int player) {
		sitka::Ref<WorkFilterMenu> menu = opener.openOverlay<WorkFilterMenu>(args, {.kind = sitka::OverlayKind::Menu, .player = player});
		if (WorkFilterMenu* shown = menu.get()) {
			shown->first.get()->focus(player);
		}
		return menu;
	}

	sitka::StyleId WorkFilterMenu::themeStyle() const {
		return sitka::styles::overlay.theme;
	}

	void WorkFilterMenu::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		list{
				  .display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kItemGap, .padding = kPad
		};
		setLayout(list);
		setFocusGroup(sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Vertical, .wrap = true});
		first = addChild<sitka::Checkbox>({
			.id = "filter_open_work",
			.label = "Rows with open work",
			.checked = filter.openWork,
			.onChange =
				[this](bool checked) {
					filter.openWork = checked;
					onChange(filter);
				},
		});
		addChild<sitka::Checkbox>({
			.id = "filter_changed",
			.label = "Rows changed from the default",
			.checked = filter.changed,
			.onChange =
				[this](bool checked) {
					filter.changed = checked;
					onChange(filter);
				},
		});
		if (colonists.empty()) {
			return;
		}
		addChild<sitka::Rectangle>({.size = {sitka::kAuto, 1.0F}, .style = {.backgroundColor = theme.get(tokens::color::lineEdge)}});
		// The clip of what scrolls leaves the focus rings their room.
		const float ring = focusRingReach(theme);
		list.padding = {ring, kScrollbarRoom, ring, ring};
		const sitka::Ref<sitka::Component> names = addChild<sitka::Component>({
			.id = "filter_colonists",
			.maxSize = {sitka::kAuto, kMostColonistsHeight},
			.margin = -ring,
			.layout = list,
			.overflow = sitka::Overflow::Scroll,
		});
		for (const WorkPrioritiesModel::Column& colonist : colonists) {
			names.addChild<sitka::Checkbox>({
				.id = "filter_" + std::to_string(colonist.id),
				.layout = {.flexShrink = 0.0F},
				.label = colonist.name,
				.checked = std::ranges::find(filter.colonists, colonist.id) != filter.colonists.end(),
				.onChange =
					[this, id = colonist.id](bool checked) {
						if (checked) {
							filter.colonists.push_back(id);
						} else {
							std::erase(filter.colonists, id);
						}
						onChange(filter);
					},
			});
		}
	}

} // namespace world_sim
