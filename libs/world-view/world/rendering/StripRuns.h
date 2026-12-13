#pragma once

// The ranged merge of rotatable-placed-items 9.2 and walls-with-height 8.3: at a close, neighbouring runs that are
// consecutive depth strips of one item view, or of one chunk of a wall graph's view, holding the same instances,
// are drawn as one ranged draw, since consecutive strips are contiguous index ranges of the mesh. GL-free;
// InstancedEntityRenderer issues the draws.

#include <assets/placement/WorldDepthSort.h>
#include <cedar/primitives/InstanceData.h>
#include "world/rendering/RunPlanner.h"

#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

namespace worldview {

	/// A run that draws a template, not a strip of a view.
	inline constexpr uint32_t kNotAView = std::numeric_limits<uint32_t>::max();

	/// One draw at a close: `count` runs of the closing list from `first`, drawn at once.
	struct RunSpan {
		uint32_t first = 0;
		uint32_t count = 1;
	};

	[[nodiscard]] inline bool sameInstances(const std::vector<cedar::InstanceData>& left, const std::vector<cedar::InstanceData>& right) {
		static_assert(sizeof(cedar::InstanceData) == 32, "compared bytewise: no padding");
		return left.size() == right.size() && (left.empty() || std::memcmp(left.data(), right.data(), left.size() * sizeof(cedar::InstanceData)) == 0);
	}

	/// Splits a close's runs, in the order they draw, into draws. `RunType` has `view` (kNotAView for a template or a
	/// wall), `wallGraph` (assets::kNotAWall for anything else) with `wallChunk` (read of a wall's run only: any other
	/// run's slot holds whatever its last wall left there), `strip`, `instances`, and `itemsApart` (no two of its
	/// view's items in the frame meet on the screen); `runs` is indexed by the planner's draw index. A merged draw
	/// draws each instance's strips together, which reorders strips of different items against each other, so runs of
	/// several instances merge only when their items are apart; one instance's strips in stored order are its own
	/// depth order, and a wall graph is one instance.
	template <typename RunType>
	void spanRuns(const RunPlanner& planner, std::span<const uint32_t> closing, const std::vector<RunType>& runs, std::vector<RunSpan>& out) {
		out.clear();
		for (uint32_t i = 0; i < closing.size(); ++i) {
			const RunType& run = runs[closing[i]];
			const bool	   wall = run.wallGraph != assets::kNotAWall;
			const bool	   strips = run.view != kNotAView || wall;
			if (!out.empty() && strips && (run.instances.size() == 1 || run.itemsApart)) {
				RunSpan&	   last = out.back();
				const uint32_t previousIndex = closing[last.first + last.count - 1];
				const RunType& previous = runs[previousIndex];
				if (previous.view == run.view && previous.wallGraph == run.wallGraph && (!wall || previous.wallChunk == run.wallChunk) &&
					run.strip == previous.strip + 1 && planner.neighbours(previousIndex, closing[i]) && sameInstances(previous.instances, run.instances)) {
					++last.count;
					continue;
				}
			}
			out.push_back({.first = i, .count = 1});
		}
	}

} // namespace worldview
