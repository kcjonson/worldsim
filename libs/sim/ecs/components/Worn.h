#pragma once

// Worn Component - what a colonist has on (docs/technical/rendering/skeleton-figures.md, sections 4.8 and 4.13): the
// garments, innermost first, each by its def's name with its colours as this colonist wears them. Rolled at spawn
// (figure/WornRoll.h). Plain values a save can hold: the layers and meshes they make are not kept here.

#include <cedar/graphics/Color.h>

#include <algorithm>
#include <string>
#include <vector>

namespace ecs {

	struct Worn {
		struct Garment {
			std::string				  defName;
			std::vector<cedar::Color> colors; ///< every colour of the garment def, in its order

			bool operator==(const Garment& other) const {
				return defName == other.defName &&
					   std::ranges::equal(colors, other.colors, [](const cedar::Color& first, const cedar::Color& second) {
						   return first.r == second.r && first.g == second.g && first.b == second.b && first.a == second.a;
					   });
			}
		};

		std::vector<Garment> garments; ///< innermost first; none is the bare body

		bool operator==(const Worn&) const = default;
	};

} // namespace ecs
