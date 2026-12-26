#pragma once

// TerrainPolygonOverlay - the water of each chunk in view, drawn over the ground to check it by eye. Off by default;
// GameScene flips it with a hotkey.
//   - the chunk's outline, thin and faint
//   - the shores of its water (cyan), and dimmer those of the water a walker gets through
//   - the border where the water goes on into the next chunk (magenta)
//   - a dot at each corner once zoomed in enough to tell them apart

#include "WorldGround.h"

#include <world/camera/WorldCamera.h>

namespace world_sim {

	class TerrainPolygonOverlay {
	  public:
		struct Args {
			world::WorldCamera*	 camera;
			const WorldGround*	 ground;
		};

		TerrainPolygonOverlay() = default;
		explicit TerrainPolygonOverlay(const Args& args);

		void			   setActive(bool value) { active = value; }
		[[nodiscard]] bool isActive() const { return active; }

		void render(int viewportW, int viewportH);

	  private:
		world::WorldCamera*	 camera = nullptr;
		const WorldGround*	 ground = nullptr;

		bool active = false;

		static constexpr float kPixelsPerMeter = 8.0F;

		// Below this many screen pixels a metre the dots would run together.
		static constexpr float kVertexDotMinPixelsPerMeter = 24.0F;
	};

} // namespace world_sim
