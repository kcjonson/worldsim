#pragma once

// The right-hand detail pane: a header (category kicker, name, type badge), then two columns. Left, a
// large preview: one framed thumbnail for a simple asset, or a 2x3 grid of seeded variants under a
// Randomize button for a procedural one (each cell a different generator seed) or an SVG ground def (each
// cell an SVG, Randomize stepping through them), the collider drawn over the first. A crop shows its stages instead, a
// row each with every variant, all at one scale. A ground tile shows
// its first variant tiled 3x3 beside the grid, so seams show. Right, the
// asset's facts, its validation issues, and its source XML in a scrolling well. A ground def also gets a
// Vectors / Bake switch; Bake swaps both columns for its GroundBakeView.
//
// A skeleton figure def shows its FigurePreview in place of both columns, its validation issues and source XML under the
// figure's own facts. A garment def shows its picture by itself, nobody in it, and beside it the same picture at the
// size a list shows it and larger, in each material it can be made of, and the text of every file it is made of: its
// XML, each slot's drawings, and any script.
//
// A parts def (rotatable-placed-items.md, section 16) shows its item view at a turn instead: step buttons, a
// degrees entry, and Left / Right (Alt for 1 degree) once the preview has focus; overlay toggles that are the
// legend; a level picker; and a sheet of the item every 15 degrees, a click on one turning the large view to it.
// Its right column lists its counts, its parts (PartsListView: a part or a placement picked there is marked in the
// large view and the sheet), its use areas and clearance, every drawing use with what it maps onto, its size in
// metres and its proportion check, and the validation issues by part.

#include "AssetThumbnail.h"
#include "FigurePreview.h"
#include "PartsListView.h"
#include "PartsPreview.h"

#include <sitka/Component.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cedar {
	class CoordinateSystem;
}

namespace sitka {
	class TextInput;
}

namespace asset_manager {

	class AssetDetailView : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			cedar::CoordinateSystem* coordinateSystem = nullptr; // the app's, for the ground bake's offscreen renders
		};

		explicit AssetDetailView(const Args& args);

		void setAsset(const std::string& defName); // empty shows a placeholder

		/// A parts def's preview turn, as the turn entry and the keys set it.
		void		   setPartsTurn(uint32_t turnQuanta);
		[[nodiscard]] uint32_t partsTurn() const { return partsTurnQuanta; }

		[[nodiscard]] const char* typeName() const override { return "AssetDetailView"; }

	  protected:
		void onMount() override;
		void update(float dt) override;

	  private:
		void build();
		void preview(sitka::Ref<sitka::Component> column);
		void stages(sitka::Ref<sitka::Component> column);
		void info(sitka::Ref<sitka::Component> column);
		void partsPreview(sitka::Ref<sitka::Component> column);
		void partsInfo(sitka::Ref<sitka::Component> column);
		void issues(sitka::Ref<sitka::Component> column);
		void garmentInfo(sitka::Ref<sitka::Component> column);
		void garmentMaterials(sitka::Ref<sitka::Component> column);
		void definitionWell(sitka::Ref<sitka::Component> column, bool fill);
		void fileWell(sitka::Ref<sitka::Component> column, const std::string& kind, const std::filesystem::path& path, bool fill);
		void applyOverlays();
		void applyMarked();
		/// The pick as a row of the list as the def stands now; nothing when there is no pick or the def no longer has it.
		[[nodiscard]] std::optional<assets::PartsListPick> pickedRow() const;
		void applyVariantSeeds();
		void randomize(); // advance to the next set of variant seeds

		static constexpr int kVariants = 6;

		std::string									   defName;
		cedar::CoordinateSystem*					   coordinateSystem;
		bool										   procedural = false;
		bool										   parts = false;
		bool										   ground = false;
		bool										   bakeMode = false; // kept across selections
		std::string									   clipPick = "walk"; // the motion clip the preview plays, kept across selections
		FigurePreviewState							   figureState; // kept across selections and reloads
		std::string									   markPick; // the mark the preview is drawn with (AssetMarks.h), empty: unmarked
		uint32_t									   variantBase = 1U;
		sitka::Ref<sitka::Component>						   content;
		std::array<sitka::Ref<AssetThumbnail>, kVariants> variants;
		sitka::Ref<AssetThumbnail>						   tiling; // a ground tile's first variant, 3x3

		// A parts def's preview; the turn, the overlays, and the level are kept across selections.
		uint32_t						 partsTurnQuanta = 0;
		PartsOverlays					 partsOverlays;
		std::optional<uint8_t>			 partsLevel; // unset: the finest
		bool							 pendingBuild = false; // a level picked: rebuilt after the event that picked it
		sitka::Ref<PartsPreview>			 largePreview;
		std::vector<sitka::Ref<PartsPreview>> sheetPreviews;
		sitka::Ref<PartsListView>			 partsList;
		sitka::Ref<sitka::TextInput>			 turnEntry;
		// The parts list's pick, held here alone, since a rebuild replaces the list. Held by the part's name and the
		// placement's offset and turn, not by index, so a level change keeps it and a reload finds the same part or
		// placement wherever the def now has it, or clears the pick when it is gone.
		std::optional<assets::PartsPickIdentity> partsPick;
	};

} // namespace asset_manager
