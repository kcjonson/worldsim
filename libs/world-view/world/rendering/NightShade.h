#pragma once

// Night over the world (docs/design/features/game-clock.md): one shade over the whole view, from the sun at the centre
// of the view, drawn after the world and under the player visibility cover. Nothing in the sim reads it.

#include "assets/ViewConfig.h"

#include <cstdint>

namespace worldview {

	// When the cover draws, its flush submits the shade before the cover's fills, so the key doesn't decide that order.
	// It matters only when the cover returns early (revealed, or no visibility system): the shade then waits in the
	// batch with the overlays, every one keyed 40 or above, and 29 sorts it under them.
	constexpr std::int32_t kNightShadeKey = 29;

	/// The shade's opacity for the sun `elevationRadians` above the horizon: none while the sun's centre is up (day and
	/// polar day), `look.darkestOpacity` at or below `look.nightElevationDegrees`, and a smoothstep between, so dusk
	/// deepens gently and settles into night.
	[[nodiscard]] float nightShadeAlpha(double elevationRadians, const assets::NightLook& look);

	class NightShade {
	  public:
		struct RenderArgs {
			/// The sun's height at the centre of the view.
			double					 sunElevationRadians = 0.0;
			const assets::NightLook& look;
			int						 viewportWidth = 0;
			int						 viewportHeight = 0;
		};

		/// Draws the shade over the whole view.
		void render(const RenderArgs& args);

		/// The opacity the last render drew at: 0 by day.
		[[nodiscard]] float lastAlpha() const { return drawnAlpha; }

	  private:
		float drawnAlpha = 0.0F;
	};

} // namespace worldview
