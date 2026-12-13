#pragma once

// The colonists view's reading of a mood episode in bursts.

#include <string>

namespace ecs {
	struct LowMoodEpisode;
}

namespace world_sim {

	/// The members `"bursts":{"landed","count"}` (null for an episode not in bursts) and `"receivers":[{"colonist","heard"}]`,
	/// each led by no comma, joined by one.
	std::string episodeBurstsJson(const ecs::LowMoodEpisode& episode);

} // namespace world_sim
