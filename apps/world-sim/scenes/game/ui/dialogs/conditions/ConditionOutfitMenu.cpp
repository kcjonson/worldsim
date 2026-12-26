#include "ConditionOutfitMenu.h"

#include "scenes/game/ui/clothing/OutfitNames.h"
#include "scenes/game/ui/components/CutText.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <sitka/components/Checkbox.h>
#include <sitka/theme/Tokens.h>
#include <sitka/theme/Variants.h>

#include <utility>

namespace world_sim {

	namespace {

		constexpr float kWidth = 248.0F; // held, so nothing moves as a name is asked for
		constexpr float kPad = 12.0F;
		constexpr float kItemGap = 8.0F;
		constexpr float kMostNamesHeight = 224.0F; // nine of them; the rest scroll
		constexpr float kScrollbarRoom = 10.0F;
		constexpr float kCheck = 24.0F; // a checkbox's box and the gap after it
		constexpr float kNameRoom = kWidth - (2.0F * kPad) - kScrollbarRoom - kCheck;

		std::string idOf(const ConditionsModel::OutfitChoice& outfit) {
			return "condition_outfit_" + std::to_string(static_cast<std::uint32_t>(outfit.id));
		}

	} // namespace

	ConditionOutfitMenu::ConditionOutfitMenu(const Args& args)
		: choices(args.choices),
		  onTick(args.onTick),
		  canName(args.canName),
		  onNew(args.onNew) {}

	sitka::Ref<ConditionOutfitMenu> ConditionOutfitMenu::open(sitka::Component& opener, const Args& args, int player) {
		sitka::Ref<ConditionOutfitMenu> menu =
			opener.openOverlay<ConditionOutfitMenu>(args, {.kind = sitka::OverlayKind::Menu, .player = player});
		if (ConditionOutfitMenu* shown = menu.get()) {
			shown->player = player;
			const std::vector<sitka::ComponentId>& outfits = shown->names.get()->getChildren();
			if (outfits.empty()) {
				shown->newOutfit.get()->focus(player);
			} else {
				shown->getContext()->find(outfits.front())->focus(player);
			}
		}
		return menu;
	}

	sitka::StyleId ConditionOutfitMenu::themeStyle() const {
		return sitka::styles::overlay.theme;
	}

	void ConditionOutfitMenu::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		setSize({kWidth, sitka::kAuto});
		sitka::Layout list{
			.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .gap = kItemGap, .padding = kPad
		};
		setLayout(list);
		setFocusGroup(sitka::FocusGroup{.orientation = sitka::FocusGroup::Orientation::Vertical, .wrap = true});
		// The clip of what scrolls leaves the focus rings their room.
		const float ring = focusRingReach(theme);
		list.padding = {ring, kScrollbarRoom, ring, ring};
		nameProbe = addChild<sitka::Text>({.visible = false, .style = sitka::styles::text::body}); // a checkbox's
		names = addChild<sitka::Component>({
			.id = "condition_outfit_names",
			.maxSize = {sitka::kAuto, kMostNamesHeight},
			.margin = -ring,
			.layout = list,
			.overflow = sitka::Overflow::Scroll,
			.pointerEvents = sitka::PointerEvents::Auto, // for the wheel between what is in it
		});
		line = addChild<sitka::Rectangle>({.size = {sitka::kAuto, 1.0F}, .style = {.backgroundColor = theme.get(tokens::color::lineEdge)}});
		newOutfit = addChild<sitka::Button>({
			.id = "condition_new_outfit",
			.layout = {.alignSelf = sitka::AlignItems::Start},
			.label = "New outfit",
			.icon = "plus",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { askForName(true); },
		});
		naming = addChild<sitka::Component>({
			.visible = false,
			.layout = {.display = sitka::Display::Flex, .gap = kItemGap, .alignItems = sitka::AlignItems::Center},
		});
		name = naming.addChild<sitka::TextInput>({
			.id = "condition_new_outfit_name",
			.size = {0.0F, sitka::sizeMetrics(theme, sitka::ControlSize::Sm).controlHeight},
			.layout = {.flexGrow = 1.0F},
			.placeholder = "Name",
			.maxLength = kLongestOutfitName,
			.onChange = [this](const std::string& typed) { makeButton.get()->setEnabled(canName(typed)); },
			.onSubmit = [this](const std::string& typed) {
				if (canName(typed)) {
					make();
				}
			},
		});
		makeButton = naming.addChild<sitka::Button>({
			.id = "condition_make_outfit",
			.enabled = false,
			.label = "Make",
			.variant = sitka::ButtonVariant::Primary,
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { make(); },
		});
		show();
	}

	void ConditionOutfitMenu::show() {
		const std::vector<ConditionsModel::OutfitChoice> outfits = choices();
		names.get()->setVisible(!outfits.empty());
		line.get()->setVisible(!outfits.empty());
		names.get()->reconcileChildren(
			outfits,
			// A checkbox keeps the label it was made with.
			[](const ConditionsModel::OutfitChoice& outfit) { return idOf(outfit) + outfit.name; },
			[this](const ConditionsModel::OutfitChoice& outfit) {
				cutToFit(*nameProbe.get(), outfit.name, kNameRoom);
				return names.addChild<sitka::Checkbox>({
					.id = idOf(outfit),
					.layout = {.flexShrink = 0.0F},
					.label = nameProbe.get()->getText(),
					.checked = outfit.ticked,
					.onChange = [this, id = outfit.id](bool ticked) { onTick(id, ticked); },
				});
			},
			[](sitka::Component& box, const ConditionsModel::OutfitChoice& outfit) {
				static_cast<sitka::Checkbox&>(box).setChecked(outfit.ticked);
			}
		);
	}

	void ConditionOutfitMenu::askForName(bool asking) {
		newOutfit.get()->setVisible(!asking);
		naming.get()->setVisible(asking);
		name.get()->setText("");
		makeButton.get()->setEnabled(false);
		if (asking) {
			name.get()->focus(player);
		} else {
			newOutfit.get()->focus(player);
		}
	}

	void ConditionOutfitMenu::make() {
		onNew(name.get()->getText());
		askForName(false);
	}

} // namespace world_sim
