#pragma once

// The episode marker (mood.md, Where it shows in the UI, World view): over each colonist holding a mood episode, a
// small round marker in the episode's severity, a constant size on the screen at any zoom, standing clear above his
// head. A colonist doing nothing visible in a mood (dawdling, lingering, sleeping in) is told apart from one idling by
// it. In a behavior in bursts the marker flashes as each burst begins, so a burst reads with the other colonist standing
// still. It reads LowMoodEpisode and decides nothing; it draws with the blocked markers, in the same batched pass.

#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <cedar/graphics/Color.h>
#include <world/camera/WorldCamera.h>

#include <glm/vec2.hpp>

#include <vector>

namespace world_sim {

	struct EpisodeMarker {
		ecs::EntityID colonist{ecs::kInvalidEntity};
		/// The top of his drawn figure, in world metres: the marker stands this far up the screen and a gap more.
		glm::vec2 headTop{0.0F, 0.0F};
		/// A burst of his episode began within the flash's game time: the marker is drawn larger.
		bool flashing = false;
	};

	/// How long the marker flashes as a burst begins, in game time (TimeSystem::simulationSeconds): a quarter of a game
	/// minute, the shortest burst and the beat between bursts, so a run of quick bursts reads as separate flashes.
	inline constexpr double kBurstFlashSeconds = 0.25;

	/// A marker for every colony member holding a mood episode, from its pick to its end.
	[[nodiscard]] std::vector<EpisodeMarker> episodeMarkers(ecs::World& world);

	class EpisodeMarkers {
	  public:
		struct Look {
			cedar::Color fill; ///< the episode's severity (theme statusWarn: no shipped episode is dangerous)
			cedar::Color rim;  ///< the ground it is cut out of (theme bgVoid)
		};

		/// Draws the markers within the view. `uiScale` is logical px per ui px.
		static void render(
			ecs::World& world, const world::WorldCamera& camera, int viewportW, int viewportH, float pixelsPerMeter, float uiScale, const Look& look
		);
	};

} // namespace world_sim
