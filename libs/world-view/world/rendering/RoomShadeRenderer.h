#pragma once

// The enclosed shade (building-construction.md, "Enclosed Look"): one flat, hard-edged darkening over each closed room,
// drawn after the world and its night and under the player visibility cover, so everything drawn over the room darkens
// with it. Its colour and strength are <RoomShade> in construction/rendering.xml. Nothing in the sim reads it.

#include "RoomFillCache.h"

#include <cedar/math/Types.h>

#include <cstdint>
#include <vector>

namespace worldview {

	// Over the night (28, NightShade.h) and under the cover (30 and 31, VisibilityCoverRenderer.h). The shade is left
	// queued behind the night: the cover's flush submits both, or with reveal on the scene's last flush, among overlays
	// keyed 40 or above.
	constexpr std::int32_t kRoomShadeKey = 29;

	class RoomShadeRenderer {
	  public:
		struct RenderArgs {
			const std::vector<ecs::RoomDetectionSystem::RoomRecord>& rooms;
			const RoomFillCache&									 fills; // synced with `rooms`
			const world::WorldCamera&								 camera;
			int														 viewportWidth = 0;
			int														 viewportHeight = 0;
			float													 pixelsPerMeter = 0.0F;
		};

		struct DrawnRoom {
			std::uint64_t roomId = 0;
			float		  alpha = 0.0F;
		};

		/// Queues the shade over every room in view.
		void render(const RenderArgs& args);

		/// The rooms the last render drew, each with the alpha it was drawn at.
		[[nodiscard]] const std::vector<DrawnRoom>& lastFrame() const { return drawn; }

	  private:
		std::vector<DrawnRoom>	 drawn;
		std::vector<cedar::Vec2> screenPoints; // reused for each room
	};

} // namespace worldview
