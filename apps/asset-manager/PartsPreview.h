#pragma once

// PartsPreview - a parts def's item view at one turn, fit to its box, with the overlays switched on
// (rotatable-placed-items.md, sections 6, 14.4 and 16). Drawn by worldview's item view drawing, the path the
// ui-sandbox's turntable and the placement ghost's overlays take: the use areas and clearance on the ground under
// the item, the footprints, collider, and depth strips over it. The scale fits the item and its areas at every
// turn, so a sheet of turns shares one scale and nothing jumps as the turn changes.
//
// The placements picked in the pane's parts list are marked over the item, each where it draws
// (assets::placementRegion), through whatever stands in front of it: washed in the footprint overlay's colour and
// edged with a line heavier than that overlay's, so a mark reads apart from the footprint outlines.

#include <assets/ItemOverlays.h>
#include <assets/ItemView.h>
#include <sitka/Component.h>
#include <world/rendering/ItemViewDrawing.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace asset_manager {

	/// Room round the farthest thing a preview draws, so nothing touches its box's edge.
	inline constexpr float kFitMargin = 1.06F;

	/// The overlays the detail pane's toggles switch.
	struct PartsOverlays {
		bool useAreas = true;
		bool clearance = true;
		bool footprints = false;
		bool collider = true;
		bool strips = false;
	};

	class PartsPreview : public sitka::Component {
	  public:
		/// Which of the pane's views it is: the large one names its use areas and edges a mark heaviest; a cell of the
		/// sheet of turns has no names and a lighter edge.
		enum class Kind : uint8_t { Large, SheetCell };

		struct Args {
			UI_COMMON_ARGS
			std::string	  defName;
			uint32_t	  turnQuanta = 0;
			PartsOverlays overlays;
			/// A detail level by index; unset is the finest, everything the art has.
			std::optional<uint8_t> level;
			Kind				   kind = Kind::Large;
			std::vector<uint32_t>  marked; ///< the placements marked, into PartsAsset::placements
		};

		explicit PartsPreview(const Args& args);

		void setTurn(uint32_t turnQuanta);
		void setOverlays(const PartsOverlays& overlays);
		void setMarked(std::vector<uint32_t> placements);

		[[nodiscard]] const char* typeName() const override { return "PartsPreview"; }

	  protected:
		void render() override;

	  private:
		/// Builds the view and overlays when the turn, level, or registry changed, and the marked regions when those or
		/// the marks did; the def, or null when there is nothing to draw.
		const assets::AssetDefinition* refresh();

		/// A short note over a preview whose view the build refused, so it isn't left blank with no word.
		void drawRefusedNote(cedar::Vec2 size);

		void drawMarked(const worldview::ItemScreenFrame& frame);

		std::string			   defName;
		uint32_t			   turnQuanta;
		PartsOverlays		   overlays;
		std::optional<uint8_t> fixedLevel;
		Kind				   kind;
		std::vector<uint32_t>  marked;

		assets::ItemView	 built;
		assets::ItemOverlays geometry;
		bool				 hasView = false;
		uint64_t			 builtGeneration = 0;
		float				 fitRadiusMeters = 1.0F;
		/// Each marked placement's region at the view's turn.
		std::vector<std::vector<glm::vec2>> markedRegions;
		bool								markedStale = true;
	};

	/// How far from the pivot a parts def's view and its areas reach at any turn, in metres.
	[[nodiscard]] float partsFitRadiusMeters(const assets::AssetDefinition& def);

	/// The level a preview draws: `level` when the def has it, else its finest.
	[[nodiscard]] uint8_t partsPreviewLevel(const assets::AssetDefinition& def, std::optional<uint8_t> level);

} // namespace asset_manager
