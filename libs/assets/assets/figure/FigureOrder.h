#pragma once

// The order a figure's parts are drawn in, back to front (docs/technical/rendering/skeleton-figures.md, section
// 5.8): each part stands for itself as a few spheres, pairs of parts are judged by the spheres that come closest on
// the screen, and the answers are sorted.

#include "assets/ViewConfig.h"

#include <glm/vec3.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace assets {

	struct OrderProxy {
		glm::vec3 point{0.0F};
		float	  radius = 0.0F;
	};

	struct OrderPart {
		std::vector<OrderProxy> proxies;
		/// Parts of one group (a limb's side, the trunk) are drawn together where the order allows; -1 for none.
		int group = -1;
		/// The trunk part every whole arm is judged against.
		bool torso = false;
		/// A part of the trunk: an arm takes one side of all of them together.
		bool trunk = false;
		/// A part of an arm: its group goes in front of the trunk or behind it as one.
		bool arm = false;
		/// Parts this one is drawn after whatever the spheres say: the head after the neck, whose top is inside it.
		std::vector<size_t> after;
	};

	struct PartOrder {
		std::vector<size_t> order; ///< back to front
		int					loops = 0; ///< parts drawn while something they must follow was still to come
	};

	[[nodiscard]] PartOrder orderParts(std::span<const OrderPart> parts, const ViewConfig& view);

	/// 1 when the part `first` stands for is nearer the viewer than `second`'s, -1 when further, 0 when the pair is
	/// not ordered: they are apart on the screen, or too near in depth to tell.
	[[nodiscard]] int nearerPart(std::span<const OrderProxy> first, std::span<const OrderProxy> second, const ViewConfig& view);

} // namespace assets
