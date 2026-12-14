#pragma once

// Night over the world (docs/design/features/game-clock.md): one shade over the whole view, from the sun at the centre
// of the view, drawn after the world and under the player visibility cover. Nothing in the sim reads it.

#include "assets/ViewConfig.h"

#include <cstdint>

namespace worldview {

	// Under the cover's fills (30 and 31), so out-of-sight and unseen ground darken by the cover's own rule, night or day.
	constexpr std::int32_t kNightShadeKey = 29;

	/// The shade's opacity for the sun `elevationRadians` above the horizon: none while the sun's centre is up (day and
	/// polar day), `look.darkestOpacity` at or below `look.nightElevationDegrees`, and a smoothstep between, so dusk
	/// deepens gently and settles into night.
	[[nodiscard]] float nightShadeAlpha(double elevationRadians, const assets::NightLook& look);

	class NightShade {
	  public:
		/// Draws the shade over the whole `viewportWidth` x `viewportHeight` view, for the sun at the centre of the view.
		void render(double sunElevationRadians, const assets::NightLook& look, int viewportWidth, int viewportHeight);

		/// The opacity the last render drew at: 0 by day.
		[[nodiscard]] float lastAlpha() const { return drawnAlpha; }

	  private:
		float drawnAlpha = 0.0F;
	};

} // namespace worldview
