#pragma once

// How much of the screen shows ground that isn't made yet, frame by frame, for the perf capture's pan
// (scripts/perf/pan.mjs, docs/technical/world-coordinates.md 13.1). It asks two things of the ground: the place under a
// point of the screen, and whether the last frame drew that place's chunk. Neither is about how the map is laid out.

#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkCoordinate.h>

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	struct Screen {
		int	  width = 0;
		int	  height = 0;
		float pixelsPerMeter = 0.0F; ///< at zoom 1
	};

	/// The share of the screen, 0 to 1, whose ground wasn't drawn: read at the middles of 64 by 36 equal cells.
	[[nodiscard]] float
	unmadeGroundShare(const world::WorldCamera& camera, const Screen& screen, const std::function<bool(world::ChunkCoordinate)>& groundDrawn);

	/// Every frame's time and unmade share from start to stop, kept in the game because a reader over the dev server
	/// can't see every frame. Off until started.
	class UnmadeGroundRecording {
	  public:
		/// /api/control?action=unmadeground: op=start starts again, empty; op=stop answers {"frames":[[ms,share],...]}.
		/// nullopt, with the message in error, for any other op, or a stop when none is running.
		std::optional<std::string> control(const std::map<std::string, std::string>& params, std::string& error);

		[[nodiscard]] bool running() const { return recording; }

		/// Once a frame while running, after its ground is drawn. A frame's time is from the one before it, so the
		/// first only sets the clock.
		void add(float share, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

	  private:
		struct Frame {
			float milliseconds = 0.0F;
			float share = 0.0F;
		};

		bool												 recording = false;
		std::optional<std::chrono::steady_clock::time_point> lastFrame;
		std::vector<Frame>									 frames;
	};

} // namespace world_sim
