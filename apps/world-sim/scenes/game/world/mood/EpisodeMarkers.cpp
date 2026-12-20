#include "EpisodeMarkers.h"

#include <assets/AssetRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Location.h>
#include <ecs/components/LowMood.h>
#include <world/rendering/DynamicEntityRenderSystem.h>
#include <world/rendering/PosedSprite.h>
#include <world/rendering/TemplateBounds.h>

#include <cedar/primitives/Primitives.h>

#include <algorithm>
#include <limits>
#include <string>
#include <utility>

namespace world_sim {

	namespace {
		// With the blocked markers: over the entities and the visibility cover, under the selection indicator and the ui.
		constexpr int32_t kMarkerKey = 96;
		constexpr float	  kRadiusUiPx = 5.0F;
		// A flashing marker is drawn this much larger, its lower edge where it was, so the flash reads at any zoom.
		constexpr float kFlashGrowth = 1.6F;
		// Between the top of his head and the marker's lower edge, clear of the selection outline drawn around him.
		constexpr float kGapUiPx = 6.0F;
	} // namespace

	std::vector<EpisodeMarker> episodeMarkers(ecs::World& world) {
		std::vector<EpisodeMarker> markers;
		assets::AssetRegistry&	   registry = assets::AssetRegistry::Get();
		auto* const				   render = world.tryGetSystem<worldview::DynamicEntityRenderSystem>();
		worldview::FigureDrawing*  figures = render != nullptr ? &render->figureDrawing() : nullptr;
		for (auto [entity, episode, location] : world.view<ecs::LowMoodEpisode, ecs::Location>()) {
			if (!ecs::isColonyMember(world, entity)) {
				continue;
			}
			// A cutout creature is drawn about its definition's pivot, where its pose puts it, so its top is the highest
			// corner of the sprite's box as drawn, over the box's middle.
			world::WorldPoint drawnAt = location.point;
			glm::vec2		  top{0.0F, 0.0F};
			// A skeleton figure the last frame drew: the crown of his head at his pose, standing or lying.
			if (const std::optional<worldview::FigureDrawing::Placed> placed = figures != nullptr ? figures->placed(entity) : std::nullopt) {
				drawnAt = placed->origin;
				top = placed->crown;
			} else if (const auto* appearance = world.getComponent<ecs::Appearance>(entity)) {
				const worldview::PosedSprite posed = worldview::posedSprite(world, entity, appearance->defName);
				const cedar::Rect bounds = worldview::templateBounds(registry.templateRecord(registry.templateId(posed.defName, appearance->traits)).mesh);
				const glm::vec2	  origin{0.0F, 0.0F};
				drawnAt = posed.pose.point.value_or(location.point);
				top = posed.toWorld(origin, appearance->scale, {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F});
				top.y = std::numeric_limits<float>::max();
				for (const glm::vec2 corner : {glm::vec2{bounds.x, bounds.y}, glm::vec2{bounds.x + bounds.width, bounds.y}, glm::vec2{bounds.x, bounds.y + bounds.height}, glm::vec2{bounds.x + bounds.width, bounds.y + bounds.height}}) {
					top.y = std::min(top.y, posed.toWorld(origin, appearance->scale, corner).y);
				}
			}
			markers.push_back({.colonist = entity, .headTop = drawnAt + top, .burstBeganAt = episode.burstBeganAt});
		}
		return markers;
	}

	std::vector<EpisodeMarker> EpisodeMarkers::frame(ecs::World& world, double realSeconds) {
		std::vector<EpisodeMarker> markers = episodeMarkers(world);
		std::vector<SeenBurst>	   seen;
		for (EpisodeMarker& marker : markers) {
			if (!marker.burstBeganAt.has_value()) {
				continue;
			}
			const auto before = std::ranges::find_if(seenBursts, [&marker](const SeenBurst& burst) {
				return burst.colonist == marker.colonist && burst.burstBeganAt == *marker.burstBeganAt;
			});
			const double seenAt = before != seenBursts.end() ? before->seenAt : realSeconds;
			marker.flashing = realSeconds - seenAt < kBurstFlashRealSeconds;
			seen.push_back({.colonist = marker.colonist, .burstBeganAt = *marker.burstBeganAt, .seenAt = seenAt});
		}
		seenBursts = std::move(seen);
		return markers;
	}

	void EpisodeMarkers::render(
		ecs::World& world, const world::WorldCamera& camera, int viewportW, int viewportH, float pixelsPerMeter, float uiScale, const Look& look,
		double realSeconds
	) {
		for (const EpisodeMarker& marker : frame(world, realSeconds)) {
			const float radius = kRadiusUiPx * (marker.flashing ? kFlashGrowth : 1.0F) * uiScale;
			cedar::Vec2 screen = camera.worldToScreen(marker.headTop, viewportW, viewportH, pixelsPerMeter);
			screen.y -= radius + kGapUiPx * uiScale;
			if (screen.x < -radius || screen.y < -radius || screen.x > static_cast<float>(viewportW) + radius ||
				screen.y > static_cast<float>(viewportH) + radius) {
				continue;
			}
			const std::string id = "episode-marker-" + std::to_string(marker.colonist);
			cedar::Primitives::drawCircle(cedar::Primitives::CircleArgs{
				.center = cedar::Vec2{screen.x, screen.y},
				.radius = radius,
				.style = cedar::CircleStyle{.fill = look.fill, .border = cedar::BorderStyle{.color = look.rim, .width = 1.5F * uiScale}},
				.id = id.c_str(),
				.key = kMarkerKey,
			});
		}
	}

} // namespace world_sim
