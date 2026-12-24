#pragma once

// A label cut to the room a small sitka::Select has for it, which can't cut one itself.

#include "scenes/game/ui/components/CutText.h"

#include <sitka/Context.h>
#include <sitka/components/Select.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Variants.h>

#include <string>

namespace world_sim {

	/// `label`, or as much of it as both `select`'s field and its list have room for. `select` has a set width and is Sm, and
	/// `probe`, a hidden text, measures.
	inline std::string cutSelectLabel(const sitka::Select& select, sitka::Text& probe, const std::string& label) {
		constexpr float	   kAroundField = 38.0F; // sitka::Select's padding, and its caret with the gap
		constexpr float	   kAroundRow = 24.0F;	 // sitka::Menu's padding and its rows'
		const float		   width = select.getSizeSpec().width.value;
		const sitka::Style field = select.getStyle();
		probe.setStyle({
			.fontFamily = field.fontFamily,
			.fontSize = sitka::sizeMetrics(select.getContext()->getTheme(), sitka::ControlSize::Sm).fontSize,
			.letterSpacing = field.letterSpacing,
			.textTransform = field.textTransform,
			.fontWeight = field.fontWeight,
		});
		cutToFit(probe, label, width - kAroundField);
		std::string inField = probe.getText();
		probe.setStyle({}); // the list's rows are in Text's own style
		cutToFit(probe, label, width - kAroundRow);
		return probe.getText().size() < inField.size() ? probe.getText() : inField;
	}

} // namespace world_sim
