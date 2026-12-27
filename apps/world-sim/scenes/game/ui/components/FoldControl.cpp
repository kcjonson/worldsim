#include "FoldControl.h"

#include <sitka/theme/Tokens.h>

namespace world_sim {

	namespace {
		constexpr float kCaret = 10.0F;
	} // namespace

	void FoldControl::setOpen(bool open) {
		caret.get()->setPointing(open ? sitka::Chevron::Pointing::Down : sitka::Chevron::Pointing::Right);
	}

	sitka::StyleId FoldControl::themeStyle() const {
		return sitka::styles::listRow.theme;
	}

	void FoldControl::onMount() {
		sitka::Control::onMount();
		setSize({kSide, kSide});
		const float inset = (kSide - kCaret) * 0.5F;
		caret = addChild<sitka::Component>({.position = {inset, inset}, .size = {kCaret, kCaret}}).addChild<sitka::Chevron>({});
	}

} // namespace world_sim
