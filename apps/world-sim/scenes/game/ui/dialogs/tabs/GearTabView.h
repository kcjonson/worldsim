#pragma once

// GearTabView - the dossier's Gear tab, after the prototype's Gear panel: a three-column paperdoll (what is
// worn, the body silhouette, back, belt and hand slots), the Field Pack (a cargo meter over its stacks),
// the Tool Belt's two quick-draw slots, and the total carry load. Built once on mount; update() sets the
// kept children.

#include <sitka/Component.h>
#include <sitka/components/ProgressBar.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	// Leaf components, in GearTabView.cpp.
	class GearSlotBox;
	class GearTextRow;
	class GearStackRow;
	class GearBeltCell;

	// One gear entry: its label, quantity and mass.
	struct GearItem {
		std::string name; // asset label (defName fallback)
		uint32_t	quantity = 0;
		float		totalKg = 0.0F;
	};

	struct GearData {
		// What is worn, by each garment's label, outermost first.
		std::vector<std::string> worn;

		// Hands. A two-hand item mirrors across both hands in the Inventory; the model collapses that
		// mirror into bothHands and leftHand, counted once.
		std::optional<GearItem> leftHand;
		std::optional<GearItem> rightHand;
		bool					bothHands = false;

		// Belt quick-draw tool slots.
		std::array<std::optional<GearItem>, 2> belt;

		// Backpack stacks, one per material.
		std::vector<GearItem> items;
		uint32_t			  slotCount = 0;
		uint32_t			  maxSlots = 0;

		// Cargo mass (tools excluded) against the colonist's strength-derived capacity.
		float cargoKg = 0.0F;
		float capacityKg = 0.0F;

		// Everything carried, tools included: hands, belt and pack.
		float totalKg = 0.0F;
		float beltKg = 0.0F;
	};

	class GearTabView : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		void update(const GearData& data);

		[[nodiscard]] const char* typeName() const override { return "GearTabView"; }

	  protected:
		void onMount() override;

	  private:
		static constexpr size_t kPackRowPool = 7; // stack rows shown before "+N more"
		static constexpr size_t kWornRowPool = 8; // garments shown before "+N more"

		std::array<sitka::Ref<GearTextRow>, kWornRowPool> wornRows;
		sitka::Ref<GearTextRow>							  wornMoreRow;
		sitka::Ref<GearTextRow>							  wornEmptyRow;

		sitka::Ref<GearSlotBox> bothHandsBox;
		sitka::Ref<GearSlotBox> leftHandBox;
		sitka::Ref<GearSlotBox> rightHandBox;

		sitka::Ref<GearTextRow>							packHeader;
		sitka::Ref<sitka::ProgressBar>						packMeter;
		std::array<sitka::Ref<GearStackRow>, kPackRowPool> packRows;
		sitka::Ref<GearTextRow>							packMoreRow;
		sitka::Ref<GearTextRow>							packEmptyRow;

		sitka::Ref<GearTextRow>				 beltHeader;
		std::array<sitka::Ref<GearBeltCell>, 2> beltCells;

		sitka::Ref<sitka::ProgressBar> totalMeter;
	};

} // namespace world_sim
