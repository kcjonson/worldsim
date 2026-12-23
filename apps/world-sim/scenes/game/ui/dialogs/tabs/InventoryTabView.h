#pragma once

// InventoryTabView - the dossier's Inventory tab: what the colonist carries at the left (the hands, the tools on the
// belt, the stacks in the pack, and the weight of it all, always in view), and past a divider what they own but don't
// have on them, grouped by where it is. Each side scrolls by itself in the room the dossier gives the tab, so neither
// list makes the dossier taller. Built once on mount; update() and setOwned() set the kept children.

#include "scenes/game/ui/adapters/ItemLabel.h"
#include "scenes/game/ui/models/OwnedElsewhereModel.h"

#include <ecs/EntityID.h>

#include <sitka/Component.h>
#include <sitka/components/ProgressBar.h>
#include <sitka/shapes/Text.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace world_sim {

	// In InventoryTabView.cpp.
	class CarrySlotBox;
	class OwnedList;

	struct CarriedItem {
		ItemName	  name;
		std::uint32_t quantity = 0;
		float		  totalKg = 0.0F;

		bool operator==(const CarriedItem&) const = default;
	};

	struct InventoryData {
		// Something that takes both hands is in leftHand alone, with bothHands set.
		std::optional<CarriedItem> leftHand;
		std::optional<CarriedItem> rightHand;
		bool					   bothHands = false;

		std::vector<CarriedItem> beltTools;
		std::size_t				 beltSlots = 0;

		std::optional<ItemName>	 back; // what is worn on the back
		std::vector<CarriedItem> packStacks;
		std::size_t				 packSlots = 0;

		float carriedKg = 0.0F; // hands, belt, and pack
		float capacityKg = 0.0F;

		bool operator==(const InventoryData&) const = default;
	};

	class InventoryTabView : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::function<void(ecs::EntityID)> onTogglePlace; // a place's heading was pressed
		};

		explicit InventoryTabView(const Args& args)
			: onTogglePlace(args.onTogglePlace) {}

		void update(const InventoryData& inventory);
		void setOwned(const OwnedElsewhere& owned);

		[[nodiscard]] const char* typeName() const override { return "InventoryTabView"; }

	  protected:
		void onMount() override;

	  private:
		void mountCarried();
		void mountOwned();

		std::function<void(ecs::EntityID)> onTogglePlace;

		sitka::Ref<CarrySlotBox>	 bothHandsBox;
		sitka::Ref<CarrySlotBox>	 leftHandBox;
		sitka::Ref<CarrySlotBox>	 rightHandBox;
		sitka::Ref<CarrySlotBox>	 beltBox;
		sitka::Ref<CarrySlotBox>	 packBox;
		sitka::Ref<sitka::Component> beltRows;
		sitka::Ref<sitka::Component> packRows;

		sitka::Ref<sitka::ProgressBar> carryMeter;
		sitka::Ref<sitka::Text>		   carryText;

		sitka::Ref<sitka::Text> ownedTotal;
		sitka::Ref<OwnedList>	ownedList;
	};

} // namespace world_sim
