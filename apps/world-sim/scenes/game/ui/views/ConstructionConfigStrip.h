#pragma once

// ConstructionConfigStrip - the strip docked above the GameplayBar while a structure tool or the field tool is
// active (building-construction D11), hidden otherwise. For the area tools, the tool picker (Rectangle,
// Paint where it is offered, Freeform), and for Paint the brush's cards: its shapes, each with its width, and
// Smaller and Larger, each with the width it would give; then material cards (click to pick), one row of thickness cards (in wall mode the
// active material's presets, in door and window mode the openings' own, a preset thicker than the wall under the pointer disabled), the
// tool's readouts, and a validity line in a status color. A field is made of nothing, so it has no material cards; its readouts end with
// its row direction. Modify shows its Add and Subtract toggle and no material cards (the foundation's material is locked), leads with
// "Modify foundation (wood)", and reads the area of the outline the commit would leave with its change. 60% of its parent's width, 70% for
// Paint's cards, and kHeight tall unless its size says otherwise; keepCardsRightOf widens it past that.

#include "scenes/game/world/construction/DrawingSystem.h"

#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	class ConstructionConfigStrip : public sitka::Rectangle {
	  public:
		static constexpr float kHeight = 56.0F;

		struct ThicknessPresetInfo {
			std::string name;
			float		thicknessMeters = 0.0F;
		};

		struct Args {
			UI_COMMON_ARGS
			std::function<void(assets::DrawingMode)>	onDrawingModeSelected; // a tool picker card
			std::function<void(geometry::BrushShape)>	onBrushShapeSelected;  // Paint's
			std::function<void(bool larger)>			onBrushStepped;		   // Paint's Smaller and Larger
			std::function<void(const std::string&)>		onMaterialSelected;
			std::function<void(const std::string&)>		onThicknessSelected;		// wall mode
			std::function<void(const std::string&)>		onOpeningThicknessSelected; // door and window mode
			std::function<void(bool subtract)>			onSubtractToggled;			// Modify's Add and Subtract toggle
		};

		explicit ConstructionConfigStrip(const Args& args);

		// {name, cost per square metre} for each material, from the registry.
		void setMaterials(std::vector<std::pair<std::string, float>> materials);
		// The active material's wall thickness presets.
		void setThicknessPresets(std::vector<ThicknessPresetInfo> presets);
		// The door and window thickness presets, thinnest first.
		void setOpeningThicknesses(std::vector<ThicknessPresetInfo> thicknesses);
		// The tool's latest status: its readouts, the validity line, the picked cards, and whether the
		// strip shows at all.
		void setStatus(const DrawingStatus& status);
		// Starts the cards no further left than `left`, in ui px from the viewport's left. The strip stays centred, growing
		// at both ends by what the cards move, so the validity line keeps its room.
		void keepCardsRightOf(float left);

		[[nodiscard]] const char* typeName() const override { return "ConstructionConfigStrip"; }

	  protected:
		void onMount() override;

	  private:
		void showCards();
		void showBrush();
		void showReadouts();
		// The strip's width and where its cards start, for what it shows and `cardsLeft`.
		void place();
		// A thickness card was pressed: the wall tool's pick, or the door and window tools'.
		void pickThickness(const std::string& name);

		std::function<void(assets::DrawingMode)>	onDrawingModeSelected;
		std::function<void(geometry::BrushShape)>			onBrushShapeSelected;
		std::function<void(bool larger)>					onBrushStepped;
		std::function<void(const std::string&)>		onMaterialSelected;
		std::function<void(const std::string&)>		onThicknessSelected;
		std::function<void(const std::string&)>		onOpeningThicknessSelected;
		std::function<void(bool subtract)>			onSubtractToggled;
		std::vector<std::pair<std::string, float>>	materials;
		std::vector<ThicknessPresetInfo>			presets;
		std::vector<ThicknessPresetInfo>			openingThicknesses;
		float												cardsLeft = 0.0F;  // as keepCardsRightOf was last told
		float										cardsMoved = 0.0F; // right of where a centred strip starts them
		bool												paintWidth = false;		// wide enough for the brush's cards
		bool										pointerOnStrip = false; // as of the last status
		DrawingStatus								status;
		sitka::ColorToken								messageColor{};
		sitka::Ref<sitka::Component>						toolPicker;
		std::vector<sitka::Ref<sitka::Component>>			toolCards;
		sitka::Ref<sitka::Component>						brushCards;
		std::array<sitka::Ref<sitka::Component>, 2>			brushShapeCards;
		sitka::Ref<sitka::Component>						smallerCard;
		sitka::Ref<sitka::Component>						largerCard;
		sitka::Ref<sitka::Component>						modifyToggle;
		std::vector<sitka::Ref<sitka::Component>>			modifyCards;
		sitka::Ref<sitka::Component>						materialCards;
		sitka::Ref<sitka::Component>						presetCards;
		sitka::Ref<sitka::Component>						readouts;
		sitka::Ref<sitka::Text>							readoutTop;
		sitka::Ref<sitka::Text>							readoutBottom;
		sitka::Ref<sitka::Text>							message;
	};

} // namespace world_sim
