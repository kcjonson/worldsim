#pragma once

// GhostRenderer - Renders a semi-transparent preview of an entity during placement.
// The item is drawn from its item view at the ghost's turn, read from the renderer's item view cache
// (InstancedEntityRenderer::ghostView, which builds it there when missing), through worldview::drawItemView with
// alpha, tinted where placement is refused. Under it, its use areas, clearance, and collider (assets::itemOverlays,
// drawn by worldview::drawItemOverlays).

#include <assets/ItemOverlays.h>
#include <cedar/math/Types.h>
#include <world/camera/WorldCamera.h>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace worldview {
	class InstancedEntityRenderer;
}

namespace world_sim {

/// Renders a ghost preview of an entity at a given world position.
/// Used during placement mode to show where the entity will be placed.
class GhostRenderer {
  public:
	GhostRenderer() = default;

	/// Starts a frame's ghosts: overlays drawn last frame are kept until endFrame, unless the asset registry has
	/// reloaded since they were made.
	void beginFrame();

	/// Render the ghost at the given world position; nothing for a def that is not a parts def
	/// @param itemViews The renderer whose item view cache the ghost's view is read from and built into
	/// @param defName Asset definition name to render
	/// @param point Where the item's pivot is
	/// @param turnQuanta The turn the item stands at on the ground
	/// @param camera World camera for coordinate transforms
	/// @param viewportWidth Viewport width in pixels
	/// @param viewportHeight Viewport height in pixels
	/// @param placing The ghost being placed, drawn over every pending install's; false for a pending install
	/// @param isValid Whether the placement position is valid (affects tint color)
	/// @param uiScale The interface size: a logical pixel of the overlays' lines and labels is this many screen pixels
	void render(worldview::InstancedEntityRenderer& itemViews,
				const std::string& defName,
				world::WorldPoint point,
				uint32_t turnQuanta,
				const world::WorldCamera& camera,
				int viewportWidth,
				int viewportHeight,
				bool placing,
				bool isValid,
				float uiScale);

	/// The reason a ghost at `point` can't go there (rotatable-placed-items 14.4), a short label beside it in the
	/// invalid tint, sized by the interface scale.
	void renderRefusal(std::string_view label, world::WorldPoint point, const world::WorldCamera& camera, int viewportWidth, int viewportHeight, float uiScale);

	/// The use areas of the item a ghost would leave with nowhere to stand, at its own spot and turn, in the refused tint
	/// (rotatable-placed-items 14.4, "Blocks another item").
	void renderBlockedUseAreas(
		const std::string& defName, world::WorldPoint point, uint32_t turnQuanta, const world::WorldCamera& camera, int viewportWidth,
		int viewportHeight, float uiScale
	);

	/// Drops the overlays no ghost drew this frame, so a drag through many turns keeps only the one it shows.
	void endFrame();

  private:
	// A ghost's overlays: the placing ghost and every pending install each hold one, by (template, turn it is seen at).
	struct HeldOverlays {
		assets::ItemOverlays overlays;
		bool				 drawn = false;
	};
	std::map<std::pair<uint32_t, uint32_t>, HeldOverlays> overlays;
	uint64_t											  overlaysGeneration = 0;
};

} // namespace world_sim
