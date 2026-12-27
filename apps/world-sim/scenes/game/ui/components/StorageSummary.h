#pragma once

// StorageSummary - a storage container in the info panel: a bar of how full it is, what is in it under Current, and what it is
// short of under Calling for (docs/design/ui/screens/storage-container.md, Panel). A list with nothing in it is left out with
// its heading. Each scrolls past its most height, and keeps its place while what it lists changes. A press on an item under
// Current calls StorageSlot::onOpenItem.

#include "scenes/game/ui/components/FullnessBar.h"
#include "scenes/game/ui/components/InfoSlot.h"

#include <sitka/Component.h>

namespace world_sim {

	class StorageSummary : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			StorageSlot storage;
		};

		explicit StorageSummary(const Args& args)
			: storage(args.storage) {}

		// Touches nothing when `shown` is what it shows already.
		void show(const StorageSlot& shown);

		[[nodiscard]] const char* typeName() const override { return "StorageSummary"; }

	  protected:
		void onMount() override;

	  private:
		// A heading over a list that scrolls.
		struct Section {
			sitka::Ref<sitka::Component> whole;
			sitka::Ref<sitka::Component> list;
		};

		void fill();

		StorageSlot				storage;
		sitka::Ref<FullnessBar> fullness;
		Section					current;
		Section					callingFor;
	};

} // namespace world_sim
