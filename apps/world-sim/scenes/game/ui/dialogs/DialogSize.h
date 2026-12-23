#pragma once

// DialogSize - one opening's size, worked out from the dialog's content and held until it closes (the sizing rule in
// docs/design/ui/design-system/components.md, Dialog). Open the dialog with its panel's height auto, and have its body
// scroll in components that are 0 tall until the panel has a height: declared 0 with a flexGrow, or stretched in a row
// that is. Until then how far each could scroll is how tall its content is. measure() everything the dialog can show,
// then hold().

#include <sitka/components/Dialog.h>

#include <initializer_list>

namespace world_sim {

	class DialogSize {
	  public:
		static constexpr float kMaxWidthPercent = 92.0F;

		explicit DialogSize(const sitka::Dialog& dialog);

		// Lays the dialog out as it is now and keeps the tallest content of `scrollers`, which lie side by side.
		void measure(std::initializer_list<const sitka::Component*> scrollers);

		// Gives the panel the size measured, capped at `maxWidthPercent` x 86% of the window; past the cap the scrollers
		// scroll.
		void hold(float maxWidthPercent = kMaxWidthPercent);

	  private:
		sitka::Rectangle& panel;
		float			  width = 0.0F;
		float			  around = 0.0F; // the panel's height besides the scrollers
		float			  tallest = 0.0F;
	};

} // namespace world_sim
