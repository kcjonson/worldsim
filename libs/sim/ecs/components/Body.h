#pragma once

// Body Component - the person a colonist is drawn as (docs/technical/rendering/skeleton-figures.md, sections 4.3 and
// 4.13). Rolled at spawn from the ranges and palettes in the figure's body.xml (figure/BodyRoll.h) and never changed.
// Plain values a save can hold: nothing derived from them (lengths, sections, meshes) is kept here.

#include <assets/figure/FigureDef.h>

#include <cstdint>
#include <string>

namespace ecs {

	struct Body {
		float		  height;	 ///< standing, metres
		float		  legs;		 ///< the share of height below the hips
		float		  shoulders; ///< half-width, metres
		float		  hips;		 ///< half-width, metres
		float		  girth;	 ///< 0 lean to 1 heavy
		float		  muscle;	 ///< 0 slight to 1 brawny
		float		  chest;	 ///< fullness, 0 to 1
		float		  head;		 ///< size factor
		uint8_t		  skin;		 ///< into the figure's skin palette
		uint8_t		  hairColor; ///< into its hair palette
		/// A style's name in the figure's hair file, not its place there: the styles are the list a mod reorders and
		/// adds to. One the file no longer has is drawn as no hair (worldview::personLook logs it).
		std::string	  hairStyle;
		assets::Beard beard;

		bool operator==(const Body&) const = default;
	};

} // namespace ecs
