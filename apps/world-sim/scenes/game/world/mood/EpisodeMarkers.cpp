#include "EpisodeMarkers.h"

#include <ecs/ColonyMembership.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/LowMood.h>
#include <world/rendering/FigureDrawing.h>
#include <world/rendering/PosedSprite.h>

#include <cedar/primitives/Primitives.h>

#include <algorithm>
#include <string>
#include <utility>

namespace world_sim {

	namespace {
		// With the blocked markers: over the entities and the visibility cover, under the selection indicator and the ui.
		constexpr int32_t kMarkerKey = 96;
		constexpr float	  kRadiusUiPx = 5.0F;
		// A flashing marker is drawn this much larger, its edge by his head where it was, so the flash reads at any zoom.
		constexpr float kFlashGrowth = 1.6F;
		// Between the end of his head and the marker's nearer edge, clear of the selection outline drawn around him.
		constexpr float kGapUiPx = 6.0F;
	} // namespace

	std::vector<EpisodeMarker> episodeMarkers(
		ecs::World& world, const worldview::DrawnMovers& movers, const worldview::FigureDrawing& figures,
		worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground
	) {
		std::vector<EpisodeMarker> markers;
		for (auto [entity, episode] : world.view<ecs::LowMoodEpisode>()) {
			const std::optional<worldview::DrawnMover> shown = movers.shown(entity);
			if (!shown.has_value() || !ecs::isColonyMember(world, entity)) {
				continue;
			}
			// A skeleton figure the last frame drew: his head at his pose, standing or lying. Anything else is a cutout
			// sprite, drawn where its pose puts it.
			EpisodeMarker marker{.colonist = entity, .headEnd = shown->place, .burstBeganAt = episode.burstBeganAt};
			if (const std::optional<worldview::FigureDrawing::Placed> placed = figures.placed(entity)) {
				const glm::vec2 end = placed->lyingHead ? placed->lyingHead->point : placed->crown;
				marker.headEnd = placed->origin + worldview::ViewFrame(placed->origin, ground).at(placed->origin).axes().toGround(end);
				if (placed->lyingHead) {
					marker.away = placed->lyingHead->away;
				}
			} else if (const auto* appearance = world.getComponent<ecs::Appearance>(entity)) {
				marker.headEnd = worldview::spriteTop(*shown, *appearance, boxes, ground);
			}
			markers.push_back(marker);
		}
		return markers;
	}

	std::vector<EpisodeMarker> EpisodeMarkers::frame(
		ecs::World& world, const worldview::DrawnMovers& movers, const worldview::FigureDrawing& figures, double realSeconds,
		worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground
	) {
		std::vector<EpisodeMarker> markers = episodeMarkers(world, movers, figures, boxes, ground);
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
		ecs::World& world, const worldview::DrawnMovers& movers, const worldview::FigureDrawing& figures,
		const world::WorldCamera& camera, int viewportW, int viewportH, float pixelsPerMeter, float uiScale, const Look& look,
		double realSeconds, worldview::TemplateBoundsCache& boxes
	) {
		for (const EpisodeMarker& marker : frame(world, movers, figures, realSeconds, boxes, camera.ground())) {
			const float radius = kRadiusUiPx * (marker.flashing ? kFlashGrowth : 1.0F) * uiScale;
			cedar::Vec2 screen = camera.worldToScreen(marker.headEnd, viewportW, viewportH, pixelsPerMeter);
			const float clear = radius + kGapUiPx * uiScale;
			screen.x += marker.away.x * clear;
			screen.y += marker.away.y * clear;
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
