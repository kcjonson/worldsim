#pragma once

// LandingSiteDetailsPanel - the "Landing Zone" pane, stacked beneath the World
// Survey in the world creator's right column during review.
//
// Shows a LandingSiteDetails (built by LandingSiteDetailsModel) in a panel
// (title "Landing Zone", kicker "Site Analysis") filling the host the scene
// gives it, its body scrolling: coords readout, biome-name header, Recommended
// badge, Temp/Rainfall stat row, a skull-pip difficulty inset, the water
// verdict, and the field-report sections. Each show() rebuilds the body; showSurveying() keeps the
// coordinates and says the landing is still being worked out.

#include "scenes/landing/LandingSiteDetailsModel.h"

#include <sitka/Component.h>
#include <sitka/theme/Theme.h>

#include <string>

namespace world_sim {

class LandingSiteDetailsPanel {
  public:
	// `host` is a flex column; the panel fills it.
	void mount(sitka::Ref<sitka::Component> host, const sitka::Theme& theme);

	void show(const LandingSiteDetails& details);
	void showSurveying(const std::string& coords);

  private:
	void resetContent();
	void addCoordinates(const std::string& coords);

	sitka::Ref<sitka::Component> body;
	sitka::Ref<sitka::Component> content;
	const sitka::Theme*	   theme = nullptr;
};

} // namespace world_sim
