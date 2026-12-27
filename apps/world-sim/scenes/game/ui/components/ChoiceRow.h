#pragma once

// ChoiceRow - a choice's label with its menu beside it: "Owner: [Ana v]".

#include "scenes/game/ui/components/InfoSlot.h"

#include <sitka/Component.h>
#include <sitka/components/Select.h>
#include <sitka/shapes/Text.h>

#include <vector>

namespace world_sim {

	class ChoiceRow : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			ChoiceSlot choice;
		};

		explicit ChoiceRow(const Args& args)
			: choice(args.choice) {}

		// Closes the open menu only when what it offers has changed.
		void show(const ChoiceSlot& shown);

		[[nodiscard]] const char* typeName() const override { return "ChoiceRow"; }

	  protected:
		void onMount() override;

	  private:
		void offer(const std::vector<ChoiceSlot::Option>& options);

		ChoiceSlot				  choice;
		sitka::Ref<sitka::Select> select;
		sitka::Ref<sitka::Text>	  probe; // measures the labels for cutSelectLabel
	};

} // namespace world_sim
