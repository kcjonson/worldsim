#include "LegHull.h"

#include <core/Vec2i64.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <ranges>

namespace vision::globe {

	using geometry::Ring;
	using geometry::Vec2i64;

	namespace {

		// The two chains between a convex ring's least and greatest corners, each in increasing order.
		void appendChains(const Ring& ring, Ring& lower, Ring& upper) {
			const std::size_t count = ring.size();
			const auto		  least = static_cast<std::size_t>(std::ranges::min_element(ring) - ring.begin());
			const auto		  most = static_cast<std::size_t>(std::ranges::max_element(ring) - ring.begin());
			for (std::size_t corner = least;; corner = (corner + 1) % count) {
				lower.push_back(ring[corner]);
				if (corner == most) {
					break;
				}
			}
			for (std::size_t corner = least;; corner = (corner + count - 1) % count) {
				upper.push_back(ring[corner]);
				if (corner == most) {
					break;
				}
			}
		}

		// Half of the hull, but for its last point: turning left only, so points in line are dropped.
		template <typename Points>
		void appendHalf(const Points& points, Ring& out) {
			const std::size_t first = out.size();
			for (const Vec2i64& point : points) {
				while (out.size() >= first + 2) {
					const Vec2i64 last = out.back() - out[out.size() - 2];
					const Vec2i64 onward = point - out.back();
					if (last.x * onward.y - last.y * onward.x > 0) {
						break;
					}
					out.pop_back();
				}
				out.push_back(point);
			}
			out.pop_back();
		}

	} // namespace

	void HullJoiner::join(const Ring& first, const Ring& second, Ring& out) {
		for (Ring* chain : {&firstLower, &firstUpper, &secondLower, &secondUpper, &lower, &upper}) {
			chain->clear();
		}
		appendChains(first, firstLower, firstUpper);
		appendChains(second, secondLower, secondUpper);
		std::ranges::merge(firstLower, secondLower, std::back_inserter(lower));
		std::ranges::merge(firstUpper, secondUpper, std::back_inserter(upper));
		out.clear();
		appendHalf(lower, out);
		appendHalf(upper | std::views::reverse, out);
	}

} // namespace vision::globe
