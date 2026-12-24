#pragma once

// ConditionRow - a line of the Conditions screen: a handle to drag it by, its place in the order, what the condition says,
// the outfits it triggers, and what takes it away, or puts a colonist's difference back to what the colony does. It is
// dropped where another row is, which marks the side it would go to. In a colonist's list one that is the colony's has no
// handle, and one that differs is outlined.

#include "scenes/game/ui/dialogs/ConditionsModel.h"

#include <sitka/components/Button.h>
#include <sitka/components/Control.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

#include <cstddef>
#include <functional>
#include <optional>

namespace world_sim {

	class ConditionRow : public sitka::Component {
	  public:
		static constexpr float kHeight = 52.0F; // the least, with its share of the gaps round it

		struct Args {
			UI_COMMON_ARGS
			ConditionsModel::Row									 row;
			std::function<void(sitka::Component& opener, int player)> onDetail;
			std::function<void(sitka::Component& opener, int player)> onOutfits;
			std::function<void()>									 onRemove;
			// Another was dropped on it, to go where it is.
			std::function<void(outfits::ConditionId dropped)> onDrop;
		};

		explicit ConditionRow(const Args& args);

		// `newPlace` counts from 0.
		void show(const ConditionsModel::Row& newRow, std::size_t newPlace);

		// The condition `drag` carries; none for another kind of drag.
		[[nodiscard]] static std::optional<outfits::ConditionId> carriedBy(const sitka::Drag& drag);
		// Marks the side of it what is dragged would go to; none takes the mark away.
		void showMark(const sitka::Drag* drag);

		[[nodiscard]] const char* typeName() const override { return "ConditionRow"; }
		void					  describe(nlohmann::json& node) const override;

	  protected:
		void onMount() override;

	  private:
		void showOutfits();

		ConditionsModel::Row									 row;
		std::size_t												 place = 0;
		std::function<void(sitka::Component& opener, int player)> onDetail;
		std::function<void(sitka::Component& opener, int player)> onOutfits;
		std::function<void()>									 onRemove;
		std::function<void(outfits::ConditionId dropped)>		 onDrop;
		sitka::Ref<sitka::Rectangle>							 box;
		sitka::Ref<sitka::Text>									 number;
		sitka::Ref<sitka::Text>									 statement;
		sitka::Ref<sitka::Component>							 outfits;
		sitka::Ref<sitka::Button>								 undo;
		sitka::Ref<sitka::Component>							 mark; // where what is dragged over it would go
	};

} // namespace world_sim
