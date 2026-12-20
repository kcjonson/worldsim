#pragma once

// Worldsim's theme on a ui context: its tokens over ui's, ui's font roles (display, body, mono) named
// for worldsim's families, and its icons. A scene applies it to its ui() in onEnter; a debug layer to
// the context it owns.

#include <sitka/Context.h>

#include <optional>
#include <span>
#include <string_view>

namespace theme {

	void apply(sitka::Context& context);

	// ui's font roles named for worldsim's families, as apply loads the theme with them.
	std::span<const sitka::FontFamilyName> fontFamilyNames();

	// The theme colour data names by its token name (`mark-chop` is theme.color.mark-chop); none when the theme has no such colour.
	[[nodiscard]] std::optional<sitka::ColorToken> colorNamed(std::string_view name);

} // namespace theme
