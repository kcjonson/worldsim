#pragma once

// How what someone has on looks (docs/technical/rendering/skeleton-figures.md, sections 4.8 and 4.13): the garments,
// innermost first and none clashing, each by its def's name with its colours. A figure is drawn from it, and a new
// colonist's clothes are rolled as one and made from it (Wearing.h). The garments themselves are the unique items in
// Inventory::worn.

#include <cedar/graphics/Color.h>

#include <algorithm>
#include <string>
#include <vector>

namespace ecs {

	struct WornLooks {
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

		bool operator==(const WornLooks&) const = default;
	};

} // namespace ecs
