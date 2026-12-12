#pragma once

// Shades of a colour, in RGB with alpha untouched, shared by everything the world view draws.

#include <cedar/graphics/Color.h>

#include <algorithm>

namespace worldview {

	/// RGB times `factor`, clamped to [0, 1].
	[[nodiscard]] inline cedar::Color darken(cedar::Color color, float factor) {
		return {
			std::clamp(color.r * factor, 0.0F, 1.0F),
			std::clamp(color.g * factor, 0.0F, 1.0F),
			std::clamp(color.b * factor, 0.0F, 1.0F),
			color.a,
		};
	}

	/// Each channel `fraction` of the way to white: c + (1 - c) * fraction.
	[[nodiscard]] inline cedar::Color lighten(cedar::Color color, float fraction) {
		const auto toward = [fraction](float channel) { return std::clamp(channel + (1.0F - channel) * fraction, 0.0F, 1.0F); };
		return {toward(color.r), toward(color.g), toward(color.b), color.a};
	}

	/// Each channel `fraction` of the way to `other`'s: c + (o - c) * fraction.
	[[nodiscard]] inline cedar::Color mixed(cedar::Color color, cedar::Color other, float fraction) {
		return {
			color.r + (other.r - color.r) * fraction,
			color.g + (other.g - color.g) * fraction,
			color.b + (other.b - color.b) * fraction,
			color.a,
		};
	}

} // namespace worldview
