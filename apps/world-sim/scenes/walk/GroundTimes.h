#pragma once

#include <GL/glew.h>

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace world_sim::walk {

	// How long the graphics card takes over two ways of drawing, in turn, so that whatever else it is doing slows both alike.
	class GroundTimes {
	  public:
		GroundTimes();
		~GroundTimes();
		GroundTimes(const GroundTimes&) = delete;
		GroundTimes& operator=(const GroundTimes&) = delete;

		using Draw = std::function<void()>;

		// One turn of each. True once there have been enough.
		bool step(const std::array<Draw, 2>& ways);

		// Milliseconds a draw, the middle one of the turns; the next step starts again.
		std::array<double, 2> finish();

	  private:
		static constexpr std::size_t kTurns = 25;
		// To a query, each over the last, so that the card is kept busy.
		static constexpr int kDraws = 8;

		GLuint							   query = 0;
		std::array<std::vector<double>, 2> times;
	};

} // namespace world_sim::walk
