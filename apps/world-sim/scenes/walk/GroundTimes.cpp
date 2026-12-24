#include "GroundTimes.h"

#include <algorithm>

namespace world_sim::walk {

	GroundTimes::GroundTimes() {
		glGenQueries(1, &query);
	}

	GroundTimes::~GroundTimes() {
		glDeleteQueries(1, &query);
	}

	bool GroundTimes::step(const std::array<Draw, 2>& ways) {
		for (std::size_t way = 0; way < ways.size(); ++way) {
			ways[way](); // what it uploads or sets up the first time isn't timed
			glFinish();
			glBeginQuery(GL_TIME_ELAPSED, query);
			for (int i = 0; i < kDraws; ++i) {
				ways[way]();
			}
			glEndQuery(GL_TIME_ELAPSED);
			GLuint64 nanoseconds = 0;
			glGetQueryObjectui64v(query, GL_QUERY_RESULT, &nanoseconds);
			times[way].push_back(static_cast<double>(nanoseconds) * 1e-6 / kDraws);
		}
		return times.front().size() >= kTurns;
	}

	std::array<double, 2> GroundTimes::finish() {
		std::array<double, 2> out{};
		for (std::size_t way = 0; way < times.size(); ++way) {
			std::vector<double>& turns = times[way];
			const auto			 middle = turns.begin() + static_cast<std::ptrdiff_t>(turns.size() / 2);
			std::nth_element(turns.begin(), middle, turns.end());
			out[way] = *middle;
			turns.clear();
		}
		return out;
	}

} // namespace world_sim::walk
