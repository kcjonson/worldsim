#include "NightShade.h"

#include <cedar/primitives/Primitives.h>

#include <algorithm>
#include <numbers>

namespace worldview {

	float nightShadeAlpha(double elevationRadians, const assets::NightLook& look) {
		const double elevationDegrees = elevationRadians * 180.0 / std::numbers::pi;
		if (elevationDegrees >= 0.0) {
			return 0.0F;
		}
		const double depth = std::clamp(elevationDegrees / static_cast<double>(look.nightElevationDegrees), 0.0, 1.0);
		const double eased = depth * depth * (3.0 - 2.0 * depth);
		return static_cast<float>(eased) * look.darkestOpacity;
	}

	void NightShade::render(double sunElevationRadians, const assets::NightLook& look, int viewportWidth, int viewportHeight) {
		drawnAlpha = nightShadeAlpha(sunElevationRadians, look);
		if (drawnAlpha <= 0.0F) {
			return;
		}
		// Batched world draws still pending would sort with the shade by key; everything before it is under it.
		cedar::Primitives::flush();
		cedar::Color fill = look.color;
		fill.a = drawnAlpha;
		cedar::Primitives::drawRect({
			.bounds = {0.0F, 0.0F, static_cast<float>(viewportWidth), static_cast<float>(viewportHeight)},
			.style = {.fill = fill},
			.id = "night-shade",
			.key = kNightShadeKey,
		});
	}

} // namespace worldview
