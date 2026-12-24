#include "EquippedTabView.h"
#include "TabStyles.h"
#include "scenes/game/ui/components/CutSelectLabel.h"
#include "scenes/game/ui/components/CutText.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <world/rendering/FigureKey.h>
#include <world/rendering/FigureStage.h>
#include <world/rendering/ItemViewDrawing.h>

#include <sitka/Context.h>
#include <sitka/components/Tooltip.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Variants.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		constexpr float kSidebarWidth = 228.0F;
		constexpr float kOutfitWidth = 200.0F;
		constexpr float kMostConditionsLabel = 340.0F; // the button has as much, and its padding, beside "Copy to..."

		const char* const kConditionsOf = "'s conditions"; // after a name

	} // namespace

	// The colonist, standing and facing the viewer in what he wears, by the mesh the world draws him with. One scale for
	// every colonist, so a tall one is taller here too. Built when he or the loaded definitions change.
	class EquippedFigure : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		[[nodiscard]] const char* typeName() const override { return "EquippedFigure"; }

		void show(const EquippedPerson& value) {
			if (value != person) {
				person = value;
				shown.reset();
			}
		}

	  protected:
		void onMount() override { setSize({sitka::percent(100.0F), sitka::percent(100.0F)}); }

		void render() override {
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			if (!shown.has_value() || generation != registry.generation()) {
				build(registry);
			}
			if (shown->pieces.empty()) {
				return;
			}
			const glm::vec2 extent = box.high - box.low;
			const glm::vec2 middle = (box.high + box.low) / 2.0F;
			const float		scale = std::min(size.x / extent.x, size.y / extent.y);
			const worldview::ItemScreenFrame frame{
				.pivot = {size.x * 0.5F - middle.x * scale, size.y * 0.5F - middle.y * scale}, .pixelsPerMeter = scale
			};
			const assets::ItemOverlayStyle& look = assets::ConstructionRegistry::Get().rendering().itemOverlays;
			for (const cedar::TessellatedMesh& piece : shown->pieces) {
				worldview::drawItemView(piece, frame, look, {.opacity = opacity(), .key = drawKey()});
			}
		}

	  private:
		void build(const assets::AssetRegistry& registry) {
			shown.emplace();
			const assets::AssetDefinition* def = registry.getDefinition(person.defName);
			if (def == nullptr || def->figure == nullptr) {
				return;
			}
			if (generation != registry.generation() || boxDef != person.defName) {
				box = worldview::stageBox(*def, std::string(assets::kStandClip), std::string(), assets::Viewpoint::Front, 1);
				boxDef = person.defName;
				generation = registry.generation();
			}
			const assets::FigureLook look = worldview::personLook(
				*def, person.body.has_value() ? &*person.body : nullptr, person.worn.has_value() ? &*person.worn : nullptr
			);
			shown = worldview::FigureStager{}.build(worldview::stageFigure(*def->figure, worldview::openingPicks(*def->figure), 0.0F), look);
		}

		EquippedPerson							   person;
		std::optional<worldview::StagedFigure> shown;
		worldview::StageBox					   box;
		std::string							   boxDef;		   ///< the figure def `box` is of
		std::optional<uint64_t>				   generation; ///< the registry's when `box` and `shown` were built
	};

	EquippedTabView::EquippedTabView(const Args& newArgs)
		: args(newArgs) {}

	void EquippedTabView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		const float			gap = theme.get(tokens::spacing::space3);
		// The tab area clips, so its edges leave the focus rings their room.
		const float	  ring = focusRingReach(theme);
		sitka::Layout column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = gap;
		column.padding = ring;
		column.flexShrink = 0.0F;
		setLayout(column);

		sitka::Ref<sitka::Component> top = addChild<sitka::Component>(
			{.layout = {.display = sitka::Display::Flex, .gap = gap, .alignItems = sitka::AlignItems::Center}}
		);
		top.addChild<sitka::Text>({.style = tabs::headingText(theme), .text = "Outfit"});
		outfit = top.addChild<sitka::Select>(
			{.id = "equipped_outfit",
			 .size = {kOutfitWidth, sitka::kAuto},
			 .controlSize = sitka::ControlSize::Sm,
			 .onChange = args.onAssign}
		);
		outfitProbe = top.addChild<sitka::Text>({.visible = false});

		sitka::Ref<sitka::Component> middle = addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = gap}});
		slots = middle.addChild<ClothingSlotBoxes>(
			{.id = "equipped_slots", .size = {0.0F, sitka::kAuto}, .layout = {.flexGrow = 1.0F}, .onSelect = args.onSelect}
		);
		figure = slots.get()->middle().addChild<EquippedFigure>({.id = "equipped_figure"});
		sidebar = middle.addChild<ClothingSlotSidebar>(
			{.id = "equipped_sidebar",
			 .size = {kSidebarWidth, ClothingSlotBoxes::kHeight},
			 .onChoose = args.onChoose,
			 .onTick = args.onTick}
		);

		sitka::Ref<sitka::Component> buttons = addChild<sitka::Component>({.layout = {.display = sitka::Display::Flex, .gap = gap}});
		copyButton = buttons.addChild<sitka::Button>({
			.id = "equipped_copy",
			.label = "Copy to...",
			.controlSize = sitka::ControlSize::Sm,
			.onPress = [this] { CopyClothingMenu::open(*copyButton.get(), {.id = "copy_clothing", .colonists = others, .onCopy = args.onCopy}); },
		});
		conditionsButton = buttons.addChild<sitka::Button>({
			.id = "equipped_conditions",
			.label = kConditionsOf,
			.controlSize = sitka::ControlSize::Sm,
			.onPress = args.onConditions,
		});
		update({});
	}

	void EquippedTabView::update(const EquippedData& equipped) {
		if (equipped.outfits != shownOutfits) { // the list closes as it is set
			shownOutfits = equipped.outfits;
			std::vector<sitka::SelectOption> options;
			for (const EquippedData::OutfitChoice& choice : shownOutfits) {
				options.push_back({.label = cutSelectLabel(*outfit.get(), *outfitProbe.get(), choice.label), .value = choice.value});
			}
			outfit.get()->setOptions(std::move(options));
			outfit.get()->setEnabled(shownOutfits.size() > 1);
		}
		outfit.get()->setValue(equipped.assigned);
		const auto assigned = std::ranges::find(shownOutfits, equipped.assigned, &EquippedData::OutfitChoice::value);
		const bool isCut = assigned != shownOutfits.end() && outfit.get()->getSelectedLabel() != assigned->label;
		outfit.get()->setTooltip(isCut ? sitka::tooltip({.description = assigned->label}) : TooltipOpener{});
		figure.get()->show(equipped.person);
		slots.get()->show(equipped.slots, equipped.selected);
		sidebar.get()->show(equipped.sidebar);
		others = equipped.others;
		copyButton.get()->setEnabled(!others.empty());
		nameConditions(equipped.name);
	}

	// A long name is cut and what follows it isn't.
	void EquippedTabView::nameConditions(const std::string& name) {
		sitka::Button& button = *conditionsButton.get();
		auto&		   label = static_cast<sitka::Text&>(*getContext()->find(button.getChildren().front()));
		label.setText(kConditionsOf);
		cutToFit(label, name, kMostConditionsLabel - label.measureExtent().size.x);
		const std::string shown = label.getText();
		button.setLabel(shown + kConditionsOf);
		button.setTooltip(shown != name ? sitka::tooltip({.description = name + kConditionsOf}) : TooltipOpener{});
	}

} // namespace world_sim
