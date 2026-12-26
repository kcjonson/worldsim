#include "ClothingFigure.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <world/rendering/FigureKey.h>
#include <world/rendering/ItemViewDrawing.h>

#include <algorithm>
#include <limits>

namespace world_sim {

	namespace {

		constexpr cedar::Color kDummyColor{0.62F, 0.62F, 0.60F, 1.0F};

		std::shared_ptr<const assets::FigureDef> dummyOf(const assets::FigureDef& figure) {
			auto dummy = std::make_shared<assets::FigureDef>(figure);
			dummy->body.base.skin = kDummyColor;
			dummy->body.base.hairStyle.clear();
			dummy->body.base.beard = assets::Beard::None;
			dummy->face.featureLod.fill(std::numeric_limits<float>::infinity()); // too fine for any level to draw
			return dummy;
		}

	} // namespace

	void ClothingFigure::onMount() {
		setSize({sitka::percent(100.0F), sitka::percent(100.0F)});
	}

	void ClothingFigure::show(const ClothingPerson& value) {
		if (value != person) {
			person = value;
			shown.reset();
		}
	}

	void ClothingFigure::render() {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		if (!shown.has_value() || generation != registry.generation()) {
			build(registry);
		}
		if (shown->pieces.empty()) {
			return;
		}
		const glm::vec2					 extent = box.high - box.low;
		const glm::vec2					 middle = (box.high + box.low) / 2.0F;
		const float						 scale = std::min(size.x / extent.x, size.y / extent.y);
		const worldview::ItemScreenFrame frame{
			.pivot = {size.x * 0.5F - middle.x * scale, size.y * 0.5F - middle.y * scale}, .pixelsPerMeter = scale
		};
		const assets::ItemOverlayStyle& look = assets::ConstructionRegistry::Get().rendering().itemOverlays;
		for (const cedar::TessellatedMesh& piece : shown->pieces) {
			worldview::drawItemView(piece, frame, look, {.opacity = opacity(), .key = drawKey()});
		}
	}

	void ClothingFigure::build(const assets::AssetRegistry& registry) {
		shown.emplace();
		const assets::AssetDefinition* def = registry.getDefinition(person.defName);
		if (def == nullptr || def->figure == nullptr) {
			return;
		}
		if (generation != registry.generation() || boxDef != person.defName) {
			box = worldview::stageBox(*def, std::string(assets::kStandClip), std::string(), assets::Viewpoint::Front, 1);
			boxDef = person.defName;
			dummy.reset();
			generation = registry.generation();
		}
		assets::FigureLook look = worldview::personLook(
			*def, person.body.has_value() ? &*person.body : nullptr, person.worn.has_value() ? &*person.worn : nullptr
		);
		if (person.isDummy) {
			if (dummy == nullptr) {
				dummy = dummyOf(*def->figure);
			}
			look.figure = dummy;
			look.body = assets::resolveBody(*dummy, dummy->body.base);
		}
		shown = worldview::FigureStager{}.build(worldview::stageFigure(*look.figure, worldview::openingPicks(*look.figure), 0.0F), look);
	}

} // namespace world_sim
