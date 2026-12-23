#pragma once

// What someone has on, as far as how it looks goes (docs/technical/rendering/skeleton-figures.md, sections 4.8 and
// 4.13): the garments, innermost first and none clashing, each by its def's name with what it is made of, which is its
// colour. A figure is drawn from it, and a new colonist's clothes are rolled as one and made from it (Wearing.h). The
// garments themselves are the unique items in Inventory::worn.

#include <string>
#include <vector>

namespace ecs {

	struct WornLooks {
		struct Garment {
			std::string defName;
			std::string material; ///< the item it is made of (ecs::UniqueItem::material)

			bool operator==(const Garment&) const = default;
		};

		std::vector<Garment> garments; ///< innermost first; none is the bare body

		bool operator==(const WornLooks&) const = default;
	};

} // namespace ecs
