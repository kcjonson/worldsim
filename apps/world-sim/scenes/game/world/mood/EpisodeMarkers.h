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
#include <world/coordinates/WorldPoint.h>
#include <world/rendering/TemplateBounds.h>

#include <optional>
#include <vector>

namespace world_sim {

	struct EpisodeMarker {
		ecs::EntityID colonist{ecs::kInvalidEntity};
		/// The top of his drawn figure: the marker stands this far up the screen and a gap more.
		world::WorldPoint headTop;
		/// When his episode's latest burst began, on TimeSystem::simulationSeconds; none before the first or out of bursts.
		std::optional<double> burstBeganAt;
		/// The marker is drawn larger: a burst began within the flash's real time (EpisodeMarkers::frame).
		bool flashing = false;
	};

	/// How long the marker flashes as a burst begins, in real seconds from the frame that first sees it begun: the same
	/// on screen at every game speed, and over while the game is paused.
	inline constexpr double kBurstFlashRealSeconds = 0.4;

	/// A marker for every colony member holding a mood episode, from its pick to its end, none flashing. Figures' boxes are
	/// read through `boxes`.
	[[nodiscard]] std::vector<EpisodeMarker> episodeMarkers(ecs::World& world, worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground);

	class EpisodeMarkers {
	  public:
		struct Look {
			cedar::Color fill; ///< the episode's severity (theme statusWarn: no shipped episode is dangerous)
			cedar::Color rim;  ///< the ground it is cut out of (theme bgVoid)
		};

		/// The markers at `realSeconds`, any steady clock's seconds: each burst flashes from the first frame that sees it
		/// begun for kBurstFlashRealSeconds. Figures' boxes are read through `boxes`.
		[[nodiscard]] std::vector<EpisodeMarker> frame(ecs::World& world, double realSeconds, worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground);

		/// Draws the markers within the view. `uiScale` is logical px per ui px.
		void render(
			ecs::World& world, const world::WorldCamera& camera, int viewportW, int viewportH, float pixelsPerMeter, float uiScale, const Look& look,
			double realSeconds, worldview::TemplateBoundsCache& boxes
		);

	  private:
		/// Each marker's latest burst, as the frames have seen it, and the real time they first did.
		struct SeenBurst {
			ecs::EntityID colonist{ecs::kInvalidEntity};
			double		  burstBeganAt = 0.0;
			double		  seenAt = 0.0;
		};
		std::vector<SeenBurst> seenBursts;
	};

} // namespace world_sim
