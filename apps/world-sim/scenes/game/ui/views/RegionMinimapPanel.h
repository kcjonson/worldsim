#pragma once

// RegionMinimapPanel - the fixed-window overview map at the top of the right stack: a compact Panel
// (title "Region", data accent, flush body) over a projected map of a fixed world window centred on the
// crash site, with the camera's viewport, colonist dots, the crash-site marker, a faint grid, the
// landing coordinates, and bearing chevrons at the inset edge for colonists outside the window. Terrain
// and click-to-navigate belong to the Minimap epic; the map is a flat inset surface, and a press on the
// panel goes no further. kWidth wide unless its size says otherwise.

#include <theme/Panel.h>

#include <cedar/math/Types.h>

#include <array>
#include <vector>

namespace world_sim {

	class RegionMinimapPanel : public theme::Panel {
	  public:
		static constexpr float kWidth = 232.0F;

		struct Args {
			UI_COMMON_ARGS
		};

		RegionMinimapPanel();

		// Once: the map window's centre, and the landing coordinates its label shows.
		void setContext(cedar::Vec2 crashSite, double latDeg, double lonDeg);
		// Each frame: the ground under the view's four corners, in order round it, and the colonists' dots, in the metres of
		// the crash site's.
		void updateData(const std::array<cedar::Vec2, 4>& viewCorners, const std::vector<cedar::Vec2>& colonistDots);

		[[nodiscard]] const char* typeName() const override { return "RegionMinimapPanel"; }

	  protected:
		void onMount() override;

	  private:
		class Map;

		sitka::Ref<Map> map;
	};

} // namespace world_sim
