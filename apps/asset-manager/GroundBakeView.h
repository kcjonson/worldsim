#pragma once

// The Bake view of a ground def (docs/technical/ground-textures.md, "Baker"): the def baked by the game's
// worldview::GroundTileBaker, then the selected variant's mips 0 to 6 side by side at their texel size,
// the same mips' heights (alpha) in gray, a zoom strip of the ground at 160 down to 3 px/m (each
// a 2x2 of four variants butted together, which shows the seams, though the game blends cells of rolled start, turn and
// variant and draws no such corner; sampled the way the runtime does: one LOD a draw with its +0.25 bias, trilinear
// between the two mips around it), and the bake's metrics and timings. Its update, which runs outside the
// frame's batch, generates every variant's paths at once on the pool and draws their heights in one
// frame, then renders one variant a frame, so the window stays live. Bakes are cached in memory by def until Reload clears them, and on
// disk in the game's per-user cache (GroundTileCache), which world-sim shares, under a key of the def and its script, so editing its XML or
// script and pressing Reload bakes it again and anything else comes back from disk. A def that fails validation shows its errors
// instead, unbaked, as the game would refuse it.

#include "TileImageStrip.h"

#include <sitka/Component.h>
#include <world/rendering/GroundTileBaker.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cedar {
	class CoordinateSystem;
}

namespace sitka {
	class Text;
}

namespace asset_manager {

	class GroundBakeView : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string					defName;
			cedar::CoordinateSystem* coordinateSystem = nullptr; // the app's, put back after each offscreen render
		};

		explicit GroundBakeView(const Args& args);

		// Drop every cached bake (after an asset reload, so the next view bakes again).
		static void clearCache();

		[[nodiscard]] const char* typeName() const override { return "GroundBakeView"; }

	  protected:
		void onMount() override;
		void update(float dt) override;

	  private:
		[[nodiscard]] worldview::GroundTileBaker baker() const;
		void									 showProblem(const std::string& what, const std::string& reason);
		void									 showBake();
		void									 showVariant();
		void									 showZoomStrip();
		void									 showReport();

		std::string									 defName;
		cedar::CoordinateSystem*					 coordinateSystem;
		std::shared_ptr<worldview::GroundTileBake>	 bake;	// the cached one when done, else the one being built
		std::vector<worldview::GroundVariantPaths>	 paths; // every variant's, while their renders are pending
		uint32_t									 variantCount = 0;
		uint32_t									 shownVariant = 0;
		bool										 baking = false;
		sitka::Ref<sitka::Text>							 status;
		sitka::Ref<TileImageStrip>						 mips;
		sitka::Ref<TileImageStrip>						 heights;
		sitka::Ref<TileImageStrip>						 zoom;
		sitka::Ref<sitka::Text>							 report;
	};

} // namespace asset_manager
