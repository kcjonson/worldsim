#pragma once

// Rolls a colonist's body from its figure's ranges and palettes (docs/technical/rendering/skeleton-figures.md,
// section 4.3), and turns a rolled body into the parameters the figure is built from. In sim, not beside the figure
// code in assets: the roll draws with ecs/RandomDraw.h and makes an ecs component, and assets links neither.

#include "ecs/components/Body.h"

#include <assets/figure/FigureDef.h>

#include <array>
#include <random>
#include <string_view>

namespace ecs {

	/// One number of a body: the name the config and the dev API write, its member, and the range it is drawn from.
	struct BodyField {
		std::string_view					 id;
		float Body::*						 value;
		assets::BodyRange assets::BodyRanges::* range;
	};

	/// In the order they are drawn: girth and muscle first, since the shoulders and hips take a term of them.
	inline constexpr std::array<BodyField, 8> kBodyFields = {{
		{"girth", &Body::girth, &assets::BodyRanges::girth},
		{"muscle", &Body::muscle, &assets::BodyRanges::muscle},
		{"height", &Body::height, &assets::BodyRanges::height},
		{"legs", &Body::legs, &assets::BodyRanges::legs},
		{"shoulders", &Body::shoulders, &assets::BodyRanges::shoulders},
		{"hips", &Body::hips, &assets::BodyRanges::hips},
		{"chest", &Body::chest, &assets::BodyRanges::chest},
		{"head", &Body::head, &assets::BodyRanges::head},
	}};

	/// A body from `rng`: one draw a number in kBodyFields order, each in 4096 steps of its range, then the skin and
	/// the hair colour, which are ecs::drawIndex's and so draw again on a rejected value: ten draws at least, and
	/// rarely more. The hair style is the base body's and there is no beard: rollHair gives him those.
	[[nodiscard]] Body rollBody(const assets::FigureDef& figure, std::mt19937& rng);

	/// `body`'s hair style and beard from `rng`, three draws whatever comes up: the style by the styles' weights, then
	/// whether he is bearded and whether that beard is full (the figure's <beards>). A style that allows no beard
	/// leaves him none. Rolled after everything else of a colonist, so a seed's body and clothes are what they were
	/// before hair was rolled. A figure whose styles all weigh nothing keeps the style it had.
	void rollHair(const assets::FigureDef& figure, Body& body, std::mt19937& rng);

	/// As the config and the dev API write a beard.
	inline constexpr std::array<std::string_view, 3> kBeardNames = {"none", "stubble", "full"};

	/// What the figure is built from for `body`. An index past a palette or the styles takes its last entry.
	[[nodiscard]] assets::BodyParameters bodyParameters(const Body& body, const assets::FigureDef& figure);

} // namespace ecs
