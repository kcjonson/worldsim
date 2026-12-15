#include "BlockedMarkers.h"

#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>
#include <assets/ViewConfig.h>
#include <ecs/EntityPosition.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <cedar/primitives/Primitives.h>

#include <algorithm>
#include <string>

namespace world_sim {

	namespace {
		// Over the entities and the visibility cover, under the selection indicator and the ui.
		constexpr int32_t kMarkerKey = 96;
		constexpr float	  kRadiusUiPx = 9.0F;
		// Between the item's top and the badge's lower edge, so it never covers the item's art.
		constexpr float kGapUiPx = 4.0F;
	} // namespace

	void BlockedMarkers::render(
		ecs::World& world, const world::WorldCamera& camera, int viewportW, int viewportH, float pixelsPerMeter, float uiScale, const Look& look
	) {
		const ecs::PlacedItemSystem* items = world.tryGetSystem<ecs::PlacedItemSystem>();
		if (items == nullptr) {
			return;
		}
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const float					 heightRatio = assets::GameViewConfig::Get().config().heightRatio;
		const float					 radius = kRadiusUiPx * uiScale;
		items->items().forEach([&](const ecs::PlacedItemIndex::Entry& entry) {
			if (entry.pending || entry.use != ecs::UseState::Blocked) {
				return;
			}
			// The top of the item's tallest part drawn above its northmost edge: the highest the item reaches on the screen.
			const assets::AssetDefinition* def = registry.getDefinition(entry.defName);
			const float					   top = def != nullptr && def->parts != nullptr ? def->parts->bodyTopMeters : 0.0F;
			float northmost = entry.position.y;
			for (const std::vector<glm::vec2>& ring : entry.world.collider) {
				for (const glm::vec2 point : ring) {
					northmost = std::min(northmost, point.y);
				}
			}
			const glm::vec2 north{entry.position.x, northmost - top * heightRatio};
			// The placed items are in the play frame until they hand out points (world-coordinates.md 13, step 16).
			cedar::Vec2 screen = camera.worldToScreen(ecs::playFramePoint(north), viewportW, viewportH, pixelsPerMeter);
			screen.y -= radius + kGapUiPx * uiScale;
			if (screen.x < -radius || screen.y < -radius || screen.x > static_cast<float>(viewportW) + radius ||
				screen.y > static_cast<float>(viewportH) + radius) {
				return;
			}
			const std::string id = "blocked-marker-" + std::to_string(entry.entity);
			cedar::Primitives::drawCircle(cedar::Primitives::CircleArgs{
				.center = cedar::Vec2{screen.x, screen.y},
				.radius = radius,
				.style = cedar::CircleStyle{.fill = look.fill, .border = cedar::BorderStyle{.color = look.rim, .width = 1.5F * uiScale}},
				.id = id.c_str(),
				.key = kMarkerKey,
			});
			cedar::Primitives::drawText(cedar::Primitives::TextArgs{
				.text = "!",
				.position = cedar::Vec2{screen.x - radius, screen.y - radius},
				.scale = uiScale,
				.color = look.mark,
				.hAlign = cedar::HorizontalAlign::Center,
				.vAlign = cedar::VerticalAlign::Middle,
				.boxWidth = radius * 2.0F,
				.boxHeight = radius * 2.0F,
				.id = id.c_str(),
				.key = kMarkerKey + 1,
			});
		});
	}

} // namespace world_sim
