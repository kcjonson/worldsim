#include "FullnessBar.h"

#include <format>

namespace world_sim {

	void FullnessBar::show(const StorageFullness& fullness) {
		const bool full = fullness.usedSlots >= fullness.slots;
		setTone(full ? sitka::Tone::Warning : sitka::Tone::Info);
		setValue(full ? 1.0F : static_cast<float>(fullness.usedSlots) / static_cast<float>(fullness.slots));
		setLabel(full ? "Full" : fullness.usedSlots == 0 ? "Empty" : "");
		setValueText(std::format("{} / {} slots", fullness.usedSlots, fullness.slots));
	}

} // namespace world_sim
