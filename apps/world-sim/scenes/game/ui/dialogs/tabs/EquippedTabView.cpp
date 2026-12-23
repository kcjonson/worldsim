#include "EquippedTabView.h"
#include "ItemNameLine.h"
#include "TabStyles.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <world/rendering/FigureKey.h>
#include <world/rendering/FigureStage.h>
#include <world/rendering/ItemViewDrawing.h>

#include <sitka/Context.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>

namespace world_sim {

	namespace {

		constexpr float kFigureWidth = 130.0F;
		constexpr float kFigureHeight = 250.0F;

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
		void onMount() override { setSize({kFigureWidth, kFigureHeight}); }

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

	void EquippedTabView::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		 row = getLayout();
		row.display = sitka::Display::Flex;
		row.gap = theme.get(tokens::spacing::space4);
		setLayout(row);

		sitka::Ref<sitka::Component> worn = addChild<sitka::Component>({
			.size = {0.0F, sitka::kAuto},
			.layout = {
				.display = sitka::Display::Flex,
				.flexDirection = sitka::FlexDirection::Column,
				.gap = theme.get(tokens::spacing::space15),
				.flexGrow = 1.0F,
			},
		});
		worn.addChild<sitka::Text>({.style = tabs::headingText(theme), .text = "Worn"});
		for (sitka::Ref<tabs::ItemNameLine>& line : wornRows) {
			line = worn.addChild<tabs::ItemNameLine>({.id = "equipped_worn_row", .visible = false, .textStyle = tabs::labelText(theme)});
		}
		wornMoreRow = worn.addChild<sitka::Text>(
			{.visible = false, .style = world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = tokens::color::textFaint})}
		);
		wornEmptyRow = worn.addChild<sitka::Text>(
			{.id = "equipped_nothing_worn",
			 .style = world_sim::text(theme, {.size = tokens::fontSize::fsXs, .color = tokens::color::textFaint}),
			 .text = "Nothing worn"}
		);

		sitka::Ref<sitka::Component> figureColumn = addChild<sitka::Component>({
			.size = {0.0F, sitka::kAuto},
			.layout = {
				.display = sitka::Display::Flex,
				.flexDirection = sitka::FlexDirection::Column,
				.alignItems = sitka::AlignItems::Center,
				.flexGrow = 1.0F,
			},
		});
		figure = figureColumn.addChild<EquippedFigure>({.id = "equipped_figure"});
		update({});
	}

	void EquippedTabView::update(const EquippedData& equipped) {
		if (figure.get() == nullptr) {
			return;
		}
		figure.get()->show(equipped.person);
		for (size_t i = 0; i < kWornRowPool; ++i) {
			tabs::ItemNameLine& line = *wornRows[i].get();
			line.setVisible(i < equipped.worn.size());
			if (i < equipped.worn.size()) {
				line.setName(equipped.worn[i]);
			}
		}
		const bool more = equipped.worn.size() > kWornRowPool;
		wornMoreRow.get()->setVisible(more);
		if (more) {
			wornMoreRow.get()->setText("+" + std::to_string(equipped.worn.size() - kWornRowPool) + " more");
		}
		const std::optional<ecs::WornLooks>& all = equipped.person.worn; // the back too, which `worn` leaves out
		wornEmptyRow.get()->setVisible(!all.has_value() || all->garments.empty());
	}

} // namespace world_sim
