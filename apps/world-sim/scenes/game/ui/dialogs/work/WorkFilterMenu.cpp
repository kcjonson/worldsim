#include "WorkFilterMenu.h"

#include "HeldPlace.h"
#include "scenes/shared/SalalUi.h"

#include <ecs/ThoughtTypes.h>
#include <ecs/WorkPriorities.h>

#include <sitka/Context.h>
#include <sitka/components/Checkbox.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <utility>

namespace world_sim {

	namespace {

		constexpr float kPad = 12.0F;
		constexpr float kItemGap = 8.0F;
		constexpr float kMostColonistsHeight = 224.0F; // nine of them; the rest scroll
		constexpr float kScrollbarRoom = 10.0F;
		constexpr float kAroundLabel = 40.0F; // sitka::Button's padding, and the caret with its gap

		const char* const kUnfiltered = "Filter";

		std::string idOf(const WorkPrioritiesModel::Column& colonist) {
			return "filter_" + std::to_string(colonist.id);
		}

		std::vector<WorkPrioritiesModel::Column> colonistsOf(std::vector<WorkPrioritiesModel::Column> columns) {
			std::erase_if(columns, [](const WorkPrioritiesModel::Column& column) { return column.id == ecs::kEveryone; });
			return columns;
		}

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
		  colonists(colonistsOf(args.colonists)),
		  onChange(args.onChange) {}

	sitka::Ref<WorkFilterMenu> WorkFilterMenu::open(sitka::Component& opener, const Args& args, int player) {
		sitka::Ref<WorkFilterMenu> menu = opener.openOverlay<WorkFilterMenu>(args, {.kind = sitka::OverlayKind::Menu, .player = player});
		if (WorkFilterMenu* shown = menu.get()) {
			shown->player = player;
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
		line = addChild<sitka::Rectangle>({.size = {sitka::kAuto, 1.0F}, .style = {.backgroundColor = theme.get(tokens::color::lineEdge)}});
		// The clip of what scrolls leaves the focus rings their room.
		const float ring = focusRingReach(theme);
		list.padding = {ring, kScrollbarRoom, ring, ring};
		names = addChild<sitka::Component>({
			.id = "filter_colonists",
			.maxSize = {sitka::kAuto, kMostColonistsHeight},
			.margin = -ring,
			.layout = list,
			.overflow = sitka::Overflow::Scroll,
		});
		showColonists();
	}

	void WorkFilterMenu::show(const WorkPrioritiesModel::Filter& inForce, const std::vector<WorkPrioritiesModel::Column>& colony) {
		std::vector<WorkPrioritiesModel::Column> now = colonistsOf(colony);
		filter = inForce;
		if (now == colonists) {
			return;
		}
		colonists = std::move(now);
		leaveTheGone();
		std::optional<HeldPlace> held;
		if (const sitka::Component* name = nameToHold()) {
			held.emplace(*names.get(), *name);
		}
		showColonists();
		if (held.has_value()) {
			(void)held->restore();
		}
	}

	bool WorkFilterMenu::isInColony(const sitka::Component& name) const {
		return std::ranges::find(colonists, name.getId(), idOf) != colonists.end();
	}

	void WorkFilterMenu::leaveTheGone() {
		sitka::Component* before = nullptr;
		bool			  isLost = false;
		for (const sitka::ComponentId id : names.get()->getChildren()) {
			sitka::Component& name = *getContext()->find(id);
			const bool		  stays = isInColony(name);
			if (stays && isLost) {
				name.focus(player);
				return;
			}
			if (name.isFocusedBy(player)) {
				if (stays) {
					return;
				}
				isLost = true;
			}
			before = stays ? &name : before;
		}
		if (isLost) {
			(before != nullptr ? before : first.get())->focus(player);
		}
	}

	sitka::Component* WorkFilterMenu::nameToHold() const {
		const float top = names.get()->getScroll().y;
		const float bottom = top + names.get()->getSize().y;
		sitka::Component* focused = nullptr;
		sitka::Component* firstShown = nullptr;
		for (const sitka::ComponentId id : names.get()->getChildren()) {
			sitka::Component& name = *getContext()->find(id);
			const cedar::Rect box = name.getBounds();
			if (box.bottom() <= top || box.y >= bottom || !isInColony(name)) {
				continue;
			}
			if (name.isHovered()) {
				return &name;
			}
			focused = name.isFocusedBy(player) ? &name : focused;
			firstShown = firstShown != nullptr ? firstShown : &name;
		}
		return focused != nullptr ? focused : firstShown;
	}

	void WorkFilterMenu::showColonists() {
		const auto isChecked = [this](const WorkPrioritiesModel::Column& colonist) {
			return std::ranges::find(filter.colonists, colonist.id) != filter.colonists.end();
		};
		line.get()->setVisible(!colonists.empty());
		names.get()->setVisible(!colonists.empty());
		names.get()->reconcileChildren(
			colonists,
			idOf,
			[&](const WorkPrioritiesModel::Column& colonist) {
				return names.addChild<sitka::Checkbox>({
					.id = idOf(colonist),
					.layout = {.flexShrink = 0.0F},
					.label = colonist.name,
					.checked = isChecked(colonist),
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
			},
			[&](sitka::Component& name, const WorkPrioritiesModel::Column& colonist) {
				static_cast<sitka::Checkbox&>(name).setChecked(isChecked(colonist));
			}
		);
	}

} // namespace world_sim
