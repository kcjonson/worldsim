#pragma once

// The episode marker (mood.md, Where it shows in the UI, World view): over each colonist holding a mood episode, a
// small round marker in the episode's severity, a constant size on the screen at any zoom, standing clear of his
// head: beyond it the way it points while he lies, above it otherwise. A colonist doing nothing visible in a mood
// (dawdling, lingering, sleeping in) is told apart from one idling by it. In a behavior in bursts the marker flashes as
// each burst begins, so a burst reads with the other colonist standing still. It reads LowMoodEpisode and decides
// nothing; it draws with the blocked markers, in the same batched pass.

#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <cedar/graphics/Color.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldPoint.h>
#include <world/rendering/DrawnMovers.h>
#include <world/rendering/TemplateBounds.h>

#include <glm/vec2.hpp>

#include <optional>
#include <vector>

namespace worldview {
	class FigureDrawing;
}

namespace world_sim {

	struct EpisodeMarker {
		ecs::EntityID colonist{ecs::kInvalidEntity};
		/// The far end of his head, which the marker stands a gap clear of: the crown of his drawn figure, lying down the
		/// end of it the way his head points, or the top of his sprite.
		world::WorldPoint headEnd;
		/// The way from there to the marker, a unit vector on the screen: the way his head points while he lies, else up.
		glm::vec2 away{0.0F, -1.0F};
		/// When his episode's latest burst began, on TimeSystem::simulationSeconds; none before the first or out of bursts.
		std::optional<double> burstBeganAt;
		/// The marker is drawn larger: a burst began within the flash's real time (EpisodeMarkers::frame).
		bool flashing = false;
	};

	/// How long the marker flashes as a burst begins, in real seconds from the frame that first sees it begun: the same
	/// on screen at every game speed, and over while the game is paused.
	inline constexpr double kBurstFlashRealSeconds = 0.4;

	/// A marker for every colony member drawn who holds a mood episode, from its pick to its end, none flashing. A head is
	/// where `figures` last drew it, or on a cutout sprite where `movers` has it, its box read through `boxes`.
	[[nodiscard]] std::vector<EpisodeMarker> episodeMarkers(
		ecs::World& world, const worldview::DrawnMovers& movers, const worldview::FigureDrawing& figures,
		worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground
	);

	class EpisodeMarkers {
	  public:
		struct Look {
			cedar::Color fill; ///< the episode's severity (theme statusWarn: no shipped episode is dangerous)
			cedar::Color rim;  ///< the ground it is cut out of (theme bgVoid)
		};

		/// The markers at `realSeconds`, any steady clock's seconds: each burst flashes from the first frame that sees it
		/// begun for kBurstFlashRealSeconds. The rest is episodeMarkers'.
		[[nodiscard]] std::vector<EpisodeMarker> frame(
			ecs::World& world, const worldview::DrawnMovers& movers, const worldview::FigureDrawing& figures, double realSeconds,
			worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground
		);

		/// Draws the markers within the view. `uiScale` is logical px per ui px.
		void render(
			ecs::World& world, const worldview::DrawnMovers& movers, const worldview::FigureDrawing& figures,
			const world::WorldCamera& camera, int viewportW, int viewportH, float pixelsPerMeter, float uiScale, const Look& look,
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
