#pragma once

// FullnessBar - how full a storage container is: the slots in use at its right, "Full" or "Empty" at its left, and the
// warning colour once every slot is in use (docs/design/ui/screens/storage-container.md, Panel).

#include "scenes/game/ui/components/InfoSlot.h"

#include <sitka/components/ProgressBar.h>

namespace world_sim {

	class FullnessBar : public sitka::ProgressBar {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		explicit FullnessBar(const Args& /*args*/)
			: sitka::ProgressBar({.controlSize = sitka::ControlSize::Sm, .inlineLabel = true}) {}

		void show(const StorageFullness& fullness);

		[[nodiscard]] const char* typeName() const override { return "FullnessBar"; }
	};

} // namespace world_sim
