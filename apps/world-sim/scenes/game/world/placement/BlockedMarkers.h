#pragma once

// The blocked marker (rotatable-placed-items 12): over each installed item with nowhere to stand, a round warning
// badge with an exclamation mark, a constant size on the screen at any zoom, standing clear above the item's tallest
// part. It reads PlacedItemIndex's use state and decides nothing.

#include <ecs/World.h>
#include <graphics/Color.h>
#include <world/camera/WorldCamera.h>

namespace world_sim {

	class BlockedMarkers {
	  public:
		struct Look {
			Foundation::Color fill; ///< the warning colour (theme statusWarn)
			Foundation::Color rim;	///< the ground it is cut out of (theme bgVoid)
			Foundation::Color mark; ///< the exclamation mark (theme textBright)
		};

		/// Draws a marker over every blocked item within the view. `uiScale` is logical px per ui px.
		static void render(
			ecs::World& world, const world::WorldCamera& camera, int viewportW, int viewportH, float pixelsPerMeter, float uiScale, const Look& look
		);
	};

} // namespace world_sim
