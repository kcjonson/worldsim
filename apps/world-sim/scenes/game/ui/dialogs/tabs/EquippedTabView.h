#pragma once

// EquippedTabView - the dossier's Equipped tab: what the colonist has on, listed, beside the colonist in it. What they
// carry, the pack on their back included, is the Inventory tab's. Built once on mount; update() sets the kept children.

#include "scenes/game/ui/adapters/ItemLabel.h"

#include <ecs/components/Body.h>
#include <ecs/figure/WornLooks.h>

#include <sitka/Component.h>
#include <sitka/shapes/Text.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	class EquippedFigure; // in EquippedTabView.cpp
	namespace tabs {
		class ItemNameLine;
	}

	// Who the tab draws: a figure def, and the person of it. None of a body or of worn is the def's own.
	struct EquippedPerson {
		std::string					  defName;
		std::optional<ecs::Body>	  body;
		std::optional<ecs::WornLooks> worn;

		bool operator==(const EquippedPerson&) const = default;
	};

	struct EquippedData {
		EquippedPerson person;

		// What is worn, each garment with what it is made of and, somebody else's, whose it is, outermost first, but for what
		// is on the back.
		std::vector<ItemName> worn;
	};

	class EquippedTabView : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		void update(const EquippedData& equipped);

		[[nodiscard]] const char* typeName() const override { return "EquippedTabView"; }

	  protected:
		void onMount() override;

	  private:
		static constexpr size_t kWornRowPool = 8; // garments shown before "+N more"

		std::array<sitka::Ref<tabs::ItemNameLine>, kWornRowPool> wornRows;
		sitka::Ref<sitka::Text>								 wornMoreRow;
		sitka::Ref<sitka::Text>								 wornEmptyRow;
		sitka::Ref<EquippedFigure>							 figure;
	};

} // namespace world_sim
