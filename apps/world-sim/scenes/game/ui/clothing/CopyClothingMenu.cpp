#include "CopyClothingMenu.h"

#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Checkbox.h>
#include <sitka/theme/Tokens.h>

#include <string>

namespace world_sim {

	namespace {

		constexpr float kPad = 12.0F;
		constexpr float kItemGap = 8.0F;
		constexpr float kMostNamesHeight = 224.0F; // nine of them; the rest scroll
		constexpr float kScrollbarRoom = 10.0F;
		constexpr float kLeastWidth = 140.0F;

	} // namespace

	CopyClothingMenu::CopyClothingMenu(const Args& args)
		: colonists(args.colonists),
		  onCopy(args.onCopy) {}

	sitka::Ref<CopyClothingMenu> CopyClothingMenu::open(sitka::Component& opener, const Args& args) {
		sitka::Ref<CopyClothingMenu> menu = opener.openOverlay<CopyClothingMenu>(args, {.kind = sitka::OverlayKind::Menu});
		if (CopyClothingMenu* shown = menu.get()) {
			shown->getContext()->find(shown->names.get()->getChildren().front())->focus();
		}
		return menu;
	}

	sitka::StyleId CopyClothingMenu::themeStyle() const {
		return sitka::styles::overlay.theme;
	}

	void CopyClothingMenu::onMount() {
		setMinSize({kLeastWidth, sitka::kAuto});
		sitka::Layout list{
			.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kItemGap, .padding = kPad
		};
		setLayout(list);
		setFocusGroup(sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Vertical, .wrap = true});
		// The clip of what scrolls leaves the focus rings their room.
		const float ring = focusRingReach(getContext()->getTheme());
		list.padding = {ring, kScrollbarRoom, ring, ring};
		names = addChild<sitka::Component>({
			.id = "copy_clothing_names",
			.maxSize = {sitka::kAuto, kMostNamesHeight},
			.margin = -ring,
			.layout = list,
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
		for (const Person& colonist : colonists) {
			names.addChild<sitka::Checkbox>({
				.id = "copy_clothing_" + std::to_string(colonist.id),
				.layout = {.flexShrink = 0.0F},
				.label = colonist.name,
				.onChange = [this, id = colonist.id](bool checked) { check(id, checked); },
			});
		}
		copyButton = addChild<sitka::Button>({
			.id = "copy_clothing_do",
			.enabled = false,
			.label = "Copy",
			.variant = sitka::ButtonVariant::Primary,
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] {
				onCopy(chosen);
				getContext()->closeOverlay(self());
			},
		});
	}

	void CopyClothingMenu::check(ecs::EntityID colonist, bool checked) {
		if (checked) {
			chosen.push_back(colonist);
		} else {
			std::erase(chosen, colonist);
		}
		copyButton.get()->setEnabled(!chosen.empty());
	}

} // namespace world_sim
