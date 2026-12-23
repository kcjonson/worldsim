#pragma once

// The order a figure's parts are drawn in, back to front (docs/technical/rendering/skeleton-figures.md, section
// 5.8): each part stands for itself as a few spheres, pairs of parts are judged by the spheres that come closest on
// the screen, and the answers are sorted.

#include "assets/ViewProjection.h"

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
		/// The torso or the neck. Of two parts it or a part of the trunk lies between, the one over it is over the
		/// other, whatever their own spheres say.
		bool spine = false;
		/// A part of the trunk, a thigh too: an arm takes one side of all of them together.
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

	[[nodiscard]] PartOrder orderParts(std::span<const OrderPart> parts, const ViewProjection& view);

	/// The rule for hair that falls down the back (section 5.8), written into the parts' `after`: with the figure's
	/// back toward the viewer the fall is after the torso, the neck, and any hang, and a pack is after the fall;
	/// otherwise the fall is after a pack, and the neck and every other part of the trunk are after both. So the hair
	/// lies on the back, under a pack, at every turn. The fall and the neck become parts of the trunk, so an arm takes
	/// one side of them and the trunk together.
	void orderHairFall(
		std::span<OrderPart> parts, size_t fall, size_t neck, std::span<const size_t> hangs, std::span<const size_t> packs, bool backToViewer
	);

	/// One arm's parts, from the shoulder out.
	struct ArmParts {
		size_t upper = 0;
		size_t fore = 0;
		size_t hand = 0;
	};

	/// The rules for something carried in both arms against the chest (section 5.8), written into the parts' `after`.
	/// The forearms and hands leave the whole-arm rule; an upper arm stays in it. The thing is after both forearms
	/// always. Facing the viewer it, the forearms, and the hands are after every part of the trunk (the parts flagged
	/// so by now), each forearm after its upper arm, and each hand after its forearm. With the back to the viewer every
	/// part of the trunk is after it, the forearms, and the hands, and each upper arm after its forearm, the thing, and
	/// both hands. Facing the viewer the thing is after each upper arm too. The neck is a part of the trunk in all of
	/// this, and with the back to the viewer the head is after the thing. A hand that reaches past the thing
	/// (`handsOver`: a log) is after it; a hand under something deeper (a crate) is before it.
	void orderCarried(
		std::span<OrderPart> parts, size_t carried, std::span<const ArmParts> arms, size_t neck, size_t head, bool backToViewer, bool handsOver
	);

	/// 1 when the part `first` stands for is nearer the viewer than `second`'s, -1 when further, 0 when the pair is
	/// not ordered: they are apart on the screen, or too near in depth to tell.
	[[nodiscard]] int nearerPart(std::span<const OrderProxy> first, std::span<const OrderProxy> second, const ViewProjection& view);

} // namespace assets
