#pragma once

// Axis-aligned boxes kept in a tree, so the ones meeting a query box are found without visiting the rest: a
// broad phase for work that would otherwise test every item against every other. Built once from all the boxes
// (median splits on the longer axis of their centres, O(n log n)); a query costs about the logarithm of the
// count plus what it finds, whatever the boxes' sizes and however they are spread.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <utility>
#include <vector>

namespace geometry {

	/// A closed box; boxes sharing only an edge or a corner meet.
	struct TreeBox {
		double lowX = 0.0;
		double lowY = 0.0;
		double highX = 0.0;
		double highY = 0.0;

		[[nodiscard]] bool meets(const TreeBox& other) const {
			return lowX <= other.highX && other.lowX <= highX && lowY <= other.highY && other.lowY <= highY;
		}
	};

	class BoxTree {
	  public:
		BoxTree() = default;

		explicit BoxTree(std::vector<TreeBox> itemBoxes)
			: boxes(std::move(itemBoxes)),
			  order(boxes.size()) {
			std::iota(order.begin(), order.end(), std::uint32_t{0});
			if (!boxes.empty()) {
				nodes.reserve(boxes.size());
				build(0, static_cast<std::uint32_t>(boxes.size()));
			}
		}

		/// Calls `visit(item)` for each item whose box meets `query`, in no set order.
		template <typename Visit>
		void each(const TreeBox& query, Visit&& visit) const {
			if (nodes.empty()) {
				return;
			}
			std::uint32_t stack[kStackDepth];
			std::size_t	  depth = 0;
			stack[depth++] = 0;
			while (depth > 0) {
				const Node& node = nodes[stack[--depth]];
				if (!node.box.meets(query)) {
					continue;
				}
				if (node.count > 0) {
					for (std::uint32_t at = node.first; at < node.first + node.count; ++at) {
						if (boxes[order[at]].meets(query)) {
							visit(static_cast<std::size_t>(order[at]));
						}
					}
					continue;
				}
				stack[depth++] = node.left;
				stack[depth++] = node.right;
			}
		}

		[[nodiscard]] std::size_t size() const { return boxes.size(); }

	  private:
		/// Items a leaf holds at most.
		static constexpr std::uint32_t kLeafItems = 4;
		/// A median split halves a node's items, so 2^32 items are under 32 levels deep; each level leaves at most
		/// one node waiting on the stack.
		static constexpr std::size_t kStackDepth = 64;

		struct Node {
			TreeBox		  box;
			std::uint32_t first = 0; // into `order`
			std::uint32_t count = 0; // 0 for an inner node
			std::uint32_t left = 0;
			std::uint32_t right = 0;
		};

		std::uint32_t build(std::uint32_t first, std::uint32_t count) {
			const auto index = static_cast<std::uint32_t>(nodes.size());
			nodes.emplace_back();
			TreeBox box = boxes[order[first]];
			double	centreLowX = box.lowX + box.highX;
			double	centreHighX = centreLowX;
			double	centreLowY = box.lowY + box.highY;
			double	centreHighY = centreLowY;
			for (std::uint32_t at = first; at < first + count; ++at) {
				const TreeBox& item = boxes[order[at]];
				box = {std::min(box.lowX, item.lowX), std::min(box.lowY, item.lowY), std::max(box.highX, item.highX), std::max(box.highY, item.highY)};
				centreLowX = std::min(centreLowX, item.lowX + item.highX);
				centreHighX = std::max(centreHighX, item.lowX + item.highX);
				centreLowY = std::min(centreLowY, item.lowY + item.highY);
				centreHighY = std::max(centreHighY, item.lowY + item.highY);
			}
			nodes[index].box = box;
			if (count <= kLeafItems) {
				nodes[index].first = first;
				nodes[index].count = count;
				return index;
			}
			const bool			splitOnX = centreHighX - centreLowX >= centreHighY - centreLowY;
			const std::uint32_t half = count / 2;
			std::nth_element(order.begin() + first, order.begin() + first + half, order.begin() + first + count, [&](std::uint32_t left, std::uint32_t right) {
				const TreeBox& leftBox = boxes[left];
				const TreeBox& rightBox = boxes[right];
				return splitOnX ? leftBox.lowX + leftBox.highX < rightBox.lowX + rightBox.highX : leftBox.lowY + leftBox.highY < rightBox.lowY + rightBox.highY;
			});
			const std::uint32_t left = build(first, half);
			const std::uint32_t right = build(first + half, count - half);
			nodes[index].left = left;
			nodes[index].right = right;
			return index;
		}

		std::vector<TreeBox>	   boxes;
		std::vector<std::uint32_t> order;
		std::vector<Node>		   nodes;
	};

} // namespace geometry
