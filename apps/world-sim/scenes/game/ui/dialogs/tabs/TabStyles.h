#pragma once

// The colonist dossier tabs' text styles on worldsim's tokens: a label, muted copy, the small print, the
// kicker, small upper-case mono tracked wide, and a section's heading.

#include "scenes/shared/SalalUi.h"

#include <cedar/graphics/PrimitiveStyles.h>

namespace world_sim::tabs {

	[[nodiscard]] inline sitka::Style labelText(const sitka::Theme& theme) {
		return world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::text});
	}

	[[nodiscard]] inline sitka::Style mutedText(const sitka::Theme& theme) {
		return world_sim::text(theme, {.size = tokens::fontSize::fsSm, .color = tokens::color::textDim});
	}

	[[nodiscard]] inline sitka::Style smallText(const sitka::Theme& theme) {
		return world_sim::text(theme, {.size = tokens::fontSize::fs2xs, .color = tokens::color::textDim});
	}

	[[nodiscard]] inline sitka::Style kickerText(const sitka::Theme& theme, sitka::ColorToken color) {
		const float size = theme.get(tokens::fontSize::fs2xs);
		return world_sim::text(theme, {.family = sitka::tokens::font::family::mono, .size = tokens::fontSize::fs2xs, .color = color})
			.extend({
				.letterSpacing = size * theme.get(tokens::letterSpacing::lsWider),
				.textTransform = cedar::TextTransform::Uppercase,
			});
	}

	[[nodiscard]] inline sitka::Style headingText(const sitka::Theme& theme) {
		const float size = theme.get(tokens::fontSize::fsSm);
		return world_sim::text(
				   theme, {.family = sitka::tokens::font::family::display, .size = tokens::fontSize::fsSm, .color = tokens::color::textBright}
		)
			.extend({
				.letterSpacing = size * theme.get(tokens::letterSpacing::lsWide),
				.textTransform = cedar::TextTransform::Uppercase,
			});
	}

} // namespace world_sim::tabs
