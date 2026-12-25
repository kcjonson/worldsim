#include "GhostRenderer.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <cedar/font/FontRenderer.h>
#include <cedar/primitives/Primitives.h>
#include <world/rendering/InstancedEntityRenderer.h>
#include <world/rendering/ItemViewDrawing.h>
#include <world/rendering/ViewFrame.h>

namespace world_sim {

namespace {
constexpr float	  kGhostAlpha = 0.5F;	  // Semi-transparent
constexpr float	  kInvalidAlpha = 0.3F;	  // More transparent when invalid
constexpr float	  kPixelsPerMeter = 8.0F; // Match GameScene constant
// Above entities, in layers: every pending install's overlays, then their bodies, then the placing ghost's overlays,
// its body, and its refusal label, so nothing drawn for a pending install covers the ghost being placed.
constexpr int32_t kPendingOverlayKey = 1000;
constexpr int32_t kPendingBodyKey = 1001;
constexpr int32_t kPlacingOverlayKey = 1002;
constexpr int32_t kPlacingBodyKey = 1003;
constexpr int32_t kRefusalKey = 1004;
constexpr float	  kRefusalPaddingPx = 3.0F;
constexpr float	  kFontBaseSize = 16.0F;

// How an item standing at `point` is seen, and where its view and overlays, laid for the turn it is seen at, are drawn.
struct SeenItem {
	worldview::StandingView	   standing;
	worldview::ItemScreenFrame frame;
};

[[nodiscard]] SeenItem seenItem(world::WorldPoint point, const world::WorldCamera& camera, int viewportWidth, int viewportHeight) {
	const worldview::StandingView standing = worldview::ViewFrame(point, camera.ground()).at(point);
	return {
		.standing = standing,
		.frame =
			{.pivot = camera.worldToScreen(point, viewportWidth, viewportHeight, kPixelsPerMeter),
			 .pixelsPerMeter = camera.worldDistanceToScreen(1.0F, kPixelsPerMeter),
			 .turn = world::ViewTurn(standing.itemRest())},
	};
}
} // namespace

void GhostRenderer::renderRefusal(
	std::string_view label, world::WorldPoint point, const world::WorldCamera& camera, int viewportWidth, int viewportHeight, float uiScale
) {
	// The look is the item overlays' (rendering.xml, <ItemOverlays>).
	const assets::ItemOverlayStyle& look = assets::ConstructionRegistry::Get().rendering().itemOverlays;
	const cedar::Vec2			pivot = camera.worldToScreen(point, viewportWidth, viewportHeight, kPixelsPerMeter);
	const cedar::Vec2			at{pivot.x + look.refusalOffsetXPx * uiScale, pivot.y + look.refusalOffsetYPx * uiScale};
	const float						scale = look.refusalTextScale * uiScale;
	const std::string				text(label);
	cedar::Color				color = worldview::colorOf(look.refusedTint);
	color.a = 1.0F;
	// The plate the area names have, so the red reads over the red-tinted ghost and anything under it.
	if (const cedar::FontRenderer* fonts = cedar::Primitives::getFontRenderer()) {
		const glm::vec2 size = fonts->MeasureText(text, scale);
		const float		pad = kRefusalPaddingPx * uiScale;
		cedar::Primitives::drawRect({
			.bounds = {at.x - pad, at.y - pad, size.x + 2.0F * pad, std::max(size.y, scale * kFontBaseSize) + 2.0F * pad},
			.style = {.fill = worldview::colorOf(look.labelBacking)},
			.id = "placement_refusal",
			.key = kRefusalKey,
		});
	}
	cedar::Primitives::drawText({
		.text = text,
		.position = at,
		.scale = scale,
		.color = color,
		.id = "placement_refusal",
		.key = kRefusalKey,
	});
}

void GhostRenderer::renderBlockedUseAreas(
	const std::string& defName, world::WorldPoint point, uint32_t turnQuanta, const world::WorldCamera& camera, int viewportWidth, int viewportHeight,
	float uiScale
) {
	const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
	if (def == nullptr || def->parts == nullptr) {
		return;
	}
	const assets::ItemOverlayStyle& look = assets::ConstructionRegistry::Get().rendering().itemOverlays;
	const SeenItem					seen = seenItem(point, camera, viewportWidth, viewportHeight);
	worldview::drawItemOverlays(
		assets::itemOverlays(*def, seen.standing.itemTurn(turnQuanta), look.hatchSpacingMeters),
		seen.frame,
		{.useAreas = true, .clearance = false, .footprints = false, .collider = false},
		look,
		{.pixel = uiScale, .opacity = 1.0F, .refused = true, .key = kPlacingOverlayKey}
	);
}

void GhostRenderer::beginFrame() {
	// A reload changes the defs the overlays were made from, and starts template ids over.
	if (const uint64_t generation = assets::AssetRegistry::Get().generation(); generation != overlaysGeneration) {
		overlays.clear();
		overlaysGeneration = generation;
	}
	for (auto& [key, held] : overlays) {
		held.drawn = false;
	}
}

void GhostRenderer::endFrame() {
	std::erase_if(overlays, [](const auto& entry) { return !entry.second.drawn; });
}

void GhostRenderer::render(worldview::InstancedEntityRenderer& itemViews,
						   const std::string& defName,
						   world::WorldPoint point,
						   uint32_t turnQuanta,
						   const world::WorldCamera& camera,
						   int viewportWidth,
						   int viewportHeight,
						   bool placing,
						   bool isValid,
						   float uiScale) {
	assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
	const uint32_t				   templateId = registry.templateId(defName, {});
	const assets::AssetDefinition* def = registry.templateRecord(templateId).def;
	if (def == nullptr || def->parts == nullptr) {
		return;
	}

	const SeenItem					seen = seenItem(point, camera, viewportWidth, viewportHeight);
	const uint32_t					seenTurn = seen.standing.itemTurn(turnQuanta);
	const assets::ItemOverlayStyle& look = assets::ConstructionRegistry::Get().rendering().itemOverlays;
	const worldview::ItemDrawStyle	ghost{
		.opacity = isValid ? kGhostAlpha : kInvalidAlpha, .refused = !isValid, .key = placing ? kPlacingBodyKey : kPendingBodyKey
	};

	auto held = overlays.find({templateId, seenTurn});
	if (held == overlays.end()) {
		held =
			overlays.emplace(std::make_pair(templateId, seenTurn), HeldOverlays{.overlays = assets::itemOverlays(*def, seenTurn, look.hatchSpacingMeters)})
				.first;
	}
	held->second.drawn = true;
	// Under the ghost, on the ground; the collider is 14.4's footprint line, the parts' own footprints the asset
	// manager's.
	worldview::drawItemOverlays(
		held->second.overlays,
		seen.frame,
		{.useAreas = true, .clearance = true, .footprints = false, .collider = true},
		look,
		{.pixel = uiScale,
		 .opacity = isValid ? 1.0F : kInvalidAlpha / kGhostAlpha,
		 .refused = !isValid,
		 .key = placing ? kPlacingOverlayKey : kPendingOverlayKey}
	);
	// The view at the turn the ghost is seen at, from the renderer's cache (rotatable-placed-items 14.4): none
	// while it is refused, which the cache logs once and holds; the overlays still draw.
	if (const cedar::TessellatedMesh* view = itemViews.ghostView(templateId, seenTurn, kPixelsPerMeter * camera.zoom())) {
		worldview::drawItemView(*view, seen.frame, look, ghost);
	}
}

} // namespace world_sim
