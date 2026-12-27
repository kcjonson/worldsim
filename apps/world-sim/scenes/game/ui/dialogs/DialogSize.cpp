#include "DialogSize.h"

#include <sitka/Context.h>

#include <algorithm>

namespace world_sim {

	namespace {

		constexpr float kMaxWidthPercent = 92.0F;
		constexpr float kMaxHeightPercent = 88.0F;

	} // namespace

	DialogSize::DialogSize(const sitka::Dialog& dialog)
		: panel(*dialog.panel().get()) {}

	void DialogSize::measure(std::initializer_list<const sitka::Component*> scrollers) {
		panel.getContext()->layout();
		width = std::max(width, panel.getSize().x);
		for (const sitka::Component* scroller : scrollers) {
			height = std::max(height, panel.getSize().y + scroller->getScrollMax().y);
		}
	}

	void DialogSize::hold() {
		panel.setMaxSize({sitka::percent(kMaxWidthPercent), sitka::percent(kMaxHeightPercent)});
		panel.setSize({width, height});
	}

} // namespace world_sim
