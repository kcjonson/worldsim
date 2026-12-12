#include "scenes/game/dev/EpisodeJson.h"

#include <ecs/components/LowMood.h>

#include <sstream>

namespace world_sim {

	std::string episodeBurstsJson(const ecs::LowMoodEpisode& episode) {
		std::ostringstream out;
		out << "\"bursts\":";
		if (episode.bursts > 0) {
			out << "{\"landed\":" << episode.landed << ",\"count\":" << episode.bursts << "}";
		} else {
			out << "null";
		}
		out << ",\"receivers\":[";
		for (std::size_t index = 0; index < episode.receivers.size(); ++index) {
			out << (index > 0 ? "," : "") << "{\"colonist\":" << static_cast<unsigned long long>(episode.receivers[index].colonist)
				<< ",\"heard\":" << episode.receivers[index].heard << "}";
		}
		out << "]";
		return out.str();
	}

} // namespace world_sim
