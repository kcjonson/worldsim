#include "assets/figure/FigureOrder.h"

#include "assets/ViewProjection.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace assets {

	namespace {

		// Two parts whose closest spheres are further apart than this many radii are not ordered.
		constexpr float kFarthestGap = 1.2F;
		// The least difference along the view ray, and then of the parts' keys, that orders a pair.
		constexpr float kLeastDepth = 0.015F;
		constexpr float kLeastKey = 0.01F;

		struct Extent {
			glm::vec2 low{std::numeric_limits<float>::max()};
			glm::vec2 high{std::numeric_limits<float>::lowest()};
			float	  key = 0.0F;
		};

		Extent extentOf(std::span<const OrderProxy> proxies, const ViewProjection& view) {
			Extent extent;
			float  key = 0.0F;
			for (const OrderProxy& proxy : proxies) {
				const glm::vec2 screen = projectToView(proxy.point, view);
				const float		reach = proxy.radius * 1.1F + 0.02F;
				extent.low = glm::min(extent.low, screen - reach);
				extent.high = glm::max(extent.high, screen + reach);
				key += viewDepth(proxy.point, view);
			}
			extent.key = proxies.empty() ? 0.0F : key / static_cast<float>(proxies.size());
			return extent;
		}

		/// 1 when `first` is nearer the viewer than `second`, -1 when further, 0 when the pair is not ordered.
		int nearer(
			std::span<const OrderProxy> first, std::span<const OrderProxy> second, const Extent& firstExtent, const Extent& secondExtent,
			const ViewProjection& view
		) {
			if (firstExtent.high.x < secondExtent.low.x || secondExtent.high.x < firstExtent.low.x || firstExtent.high.y < secondExtent.low.y ||
				secondExtent.high.y < firstExtent.low.y) {
				return 0;
			}
			float			  best = std::numeric_limits<float>::max();
			const OrderProxy* firstClosest = nullptr;
			const OrderProxy* secondClosest = nullptr;
			for (const OrderProxy& one : first) {
				for (const OrderProxy& other : second) {
					const float gap = glm::distance(projectToView(one.point, view), projectToView(other.point, view)) / (one.radius + other.radius);
					if (gap < best) {
						best = gap;
						firstClosest = &one;
						secondClosest = &other;
					}
				}
			}
			if (firstClosest == nullptr || best > kFarthestGap) {
				return 0;
			}
			const float depth = viewDepth(firstClosest->point, view) - viewDepth(secondClosest->point, view);
			if (std::abs(depth) > kLeastDepth) {
				return depth > 0.0F ? 1 : -1;
			}
			const float key = firstExtent.key - secondExtent.key;
			return std::abs(key) > kLeastKey ? (key > 0.0F ? 1 : -1) : 0;
		}

	} // namespace

	int nearerPart(std::span<const OrderProxy> first, std::span<const OrderProxy> second, const ViewProjection& view) {
		return nearer(first, second, extentOf(first, view), extentOf(second, view), view);
	}

	void orderHairFall(
		std::span<OrderPart> parts, size_t fall, size_t neck, std::span<const size_t> hangs, std::span<const size_t> packs, bool backToViewer
	) {
		// An arm takes one side of the fall, the neck under it, and the trunk together. Ordered against the fall or
		// the neck alone by its spheres, an arm closed a loop through a pack or the torso.
		parts[fall].trunk = true;
		parts[neck].trunk = true;
		if (backToViewer) {
			for (size_t part = 0; part < parts.size(); ++part) {
				if (parts[part].torso || part == neck) {
					parts[fall].after.push_back(part);
				}
			}
			parts[fall].after.insert(parts[fall].after.end(), hangs.begin(), hangs.end());
			for (const size_t pack : packs) {
				parts[pack].after.push_back(fall);
			}
			return;
		}
		parts[fall].after.insert(parts[fall].after.end(), packs.begin(), packs.end());
		for (size_t part = 0; part < parts.size(); ++part) {
			const bool pack = std::ranges::find(packs, part) != packs.end();
			if (part != fall && !pack && parts[part].trunk) {
				parts[part].after.push_back(fall);
				// What is after the fall is after the pack behind it too, or a pack its spheres put over a thigh
				// would close a loop through the fall.
				parts[part].after.insert(parts[part].after.end(), packs.begin(), packs.end());
			}
		}
	}

	void orderCarried(
		std::span<OrderPart> parts, size_t carried, std::span<const ArmParts> arms, size_t neck, size_t head, bool backToViewer, bool handsOver
	) {
		const auto after = [&](size_t part, size_t other) { parts[part].after.push_back(other); };
		// Judged by its spheres, the neck of a man crouched over the thing with his back to the viewer came before
		// it, and closed a loop through his torso.
		parts[neck].trunk = true;
		if (backToViewer) {
			after(head, carried);
		}
		std::vector<size_t> trunk;
		for (size_t part = 0; part < parts.size(); ++part) {
			if (parts[part].trunk) {
				trunk.push_back(part);
			}
		}
		for (const ArmParts& arm : arms) {
			// The upper arm stays in the whole-arm rule, alone: it takes one side of the whole trunk.
			parts[arm.fore].arm = false;
			parts[arm.hand].arm = false;
			after(carried, arm.fore);
			if (handsOver) {
				after(arm.hand, carried);
			} else {
				after(carried, arm.hand);
			}
			if (backToViewer) {
				after(arm.upper, arm.fore);
				after(arm.upper, carried);
				for (const ArmParts& other : arms) {
					after(arm.upper, other.hand);
				}
				if (handsOver) {
					after(arm.hand, arm.fore);
				}
			} else {
				after(arm.fore, arm.upper);
				after(arm.hand, arm.fore);
				// Judged by its spheres, the upper arm of a man leaning forward over the thing came after it, and
				// closed a loop through his forearm.
				after(carried, arm.upper);
			}
			// Judged part by part against a pack or a coat's skirt, a forearm closed a loop through the torso.
			for (const size_t part : trunk) {
				for (const size_t held : {arm.fore, arm.hand}) {
					backToViewer ? after(part, held) : after(held, part);
				}
			}
		}
		for (const size_t part : trunk) {
			backToViewer ? after(part, carried) : after(carried, part);
		}
	}

	PartOrder orderParts(std::span<const OrderPart> parts, const ViewProjection& view) {
		const size_t		count = parts.size();
		std::vector<Extent> extents;
		for (const OrderPart& part : parts) {
			extents.push_back(extentOf(part.proxies, view));
		}

		// Each arm against the torso, judged once with all the arm's spheres together.
		std::map<int, int> armSide;
		const auto		   torso = std::ranges::find(parts, true, &OrderPart::torso);
		if (torso != parts.end()) {
			std::map<int, std::vector<OrderProxy>> arms;
			for (const OrderPart& part : parts) {
				if (part.arm && part.group >= 0) {
					arms[part.group].insert(arms[part.group].end(), part.proxies.begin(), part.proxies.end());
				}
			}
			for (const auto& [group, proxies] : arms) {
				armSide[group] = nearer(proxies, torso->proxies, extentOf(proxies, view), extents[static_cast<size_t>(torso - parts.begin())], view);
			}
		}

		// after[i][j]: part i is drawn after part j. ruled[i][j]: by a rule, so the trunk does not turn it.
		std::vector<std::vector<bool>> after(count, std::vector<bool>(count, false));
		std::vector<std::vector<bool>> ruled = after;
		for (size_t first = 0; first < count; ++first) {
			for (size_t second = first + 1; second < count; ++second) {
				const OrderPart& one = parts[first];
				const OrderPart& other = parts[second];
				int				 side = 0;
				if (std::ranges::find(one.after, second) != one.after.end()) {
					side = 1;
					ruled[first][second] = true;
				} else if (std::ranges::find(other.after, first) != other.after.end()) {
					side = -1;
					ruled[second][first] = true;
				} else if (one.trunk && other.arm && armSide.contains(other.group)) {
					// One part of an arm turned alone would split it round the trunk.
					side = -armSide[other.group];
					ruled[first][second] = ruled[second][first] = true;
				} else if (other.trunk && one.arm && armSide.contains(one.group)) {
					side = armSide[one.group];
					ruled[first][second] = ruled[second][first] = true;
				} else {
					side = nearer(one.proxies, other.proxies, extents[first], extents[second], view);
				}
				if (side > 0) {
					after[first][second] = true;
				} else if (side < 0) {
					after[second][first] = true;
				}
			}
		}

		for (size_t between = 0; between < count; ++between) {
			if (!parts[between].spine && !parts[between].trunk) {
				continue;
			}
			for (size_t over = 0; over < count; ++over) {
				for (size_t under = 0; under < count; ++under) {
					if (after[over][between] && after[between][under] && after[under][over] && !ruled[under][over]) {
						after[under][over] = false;
						after[over][under] = true;
					}
				}
			}
		}

		PartOrder		  result;
		std::vector<bool> left(count, true);
		int				  lastGroup = -1;
		for (size_t drawn = 0; drawn < count; ++drawn) {
			size_t pick = count;
			bool   pickReady = false;
			bool   pickSame = false;
			for (size_t part = 0; part < count; ++part) {
				if (!left[part]) {
					continue;
				}
				bool ready = true;
				for (size_t other = 0; other < count && ready; ++other) {
					ready = !(after[part][other] && left[other]);
				}
				const bool same = ready && lastGroup >= 0 && parts[part].group == lastGroup;
				if (pick == count || (ready && !pickReady) || (ready == pickReady && same && !pickSame) ||
					(ready == pickReady && same == pickSame && extents[part].key < extents[pick].key)) {
					pick = part;
					pickReady = ready;
					pickSame = same;
				}
			}
			if (!pickReady) {
				++result.loops;
			}
			left[pick] = false;
			result.order.push_back(pick);
			lastGroup = parts[pick].group;
		}
		return result;
	}

} // namespace assets
