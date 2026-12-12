#include "EpisodeMarkers.h"

#include <assets/AssetRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/FacingDirection.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Transform.h>
#include <world/rendering/TemplateBounds.h>

#include <cedar/primitives/Primitives.h>

#include <algorithm>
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
		for (auto [entity, episode, position] : world.view<ecs::LowMoodEpisode, ecs::Position>()) {
			if (!ecs::isColonyMember(world, entity)) {
				continue;
			}
			// The figure is drawn about its definition's pivot, his position, so its top is the sprite's highest point.
			float top = position.value.y;
			if (const auto* appearance = world.getComponent<ecs::Appearance>(entity)) {
				std::string drawn = appearance->defName;
				if (const auto* facing = world.getComponent<ecs::FacingDirection>(entity)) {
					drawn += ecs::directionSuffix(facing->direction);
				}
				const cedar::Rect bounds = worldview::templateBounds(registry.templateRecord(registry.templateId(drawn, appearance->traits)).mesh);
				top += bounds.y * appearance->scale;
			}
			markers.push_back({.colonist = entity, .headTop = {position.value.x, top}, .burstBeganAt = episode.burstBeganAt});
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
			cedar::Vec2 screen = camera.worldToScreen(marker.headTop.x, marker.headTop.y, viewportW, viewportH, pixelsPerMeter);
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
