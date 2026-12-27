#pragma once

// The mark on a locked door (docs/design/game-systems/world/doors.md): a small padlock on the leaf, or on top of the wall
// where the leaf is out of view, over every built door set to stay locked that the player has seen and last saw shut. It is
// drawn over the world each frame from the door's setting, so it is in no wall view's key.

#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <construction/LockedRooms.h>
#include <ecs/World.h>
#include <sitka/icons/IconService.h>
#include <sitka/theme/Theme.h>
#include <world/camera/WorldCamera.h>
#include <world/rendering/WallView.h>

#include <cedar/math/Types.h>

#include <vector>

namespace world_sim {

	class LockMarks {
	  public:
		struct View {
			ecs::World&							   world;
			const construction::ConstructionWorld& construction;
			const world::WorldCamera&			   camera;
			int									   viewportWidth = 0;
			int									   viewportHeight = 0;
			float								   pixelsPerMeter = 0.0F;
			float								   uiScale = 1.0F; // logical px per ui px
			worldview::WallLook					   look = worldview::WallLook::ShortWalls;
			const assets::ViewConfig&			   config;
		};

		// In logical px: its middle, and the side of the square it is drawn in.
		struct Mark {
			construction::OpeningId door = construction::kInvalidOpening;
			cedar::Vec2				centre;
			float					size = 0.0F;
		};

		// The marks in the view, by door id.
		[[nodiscard]] const std::vector<Mark>& marksIn(const View& view);

		void render(const View& view, sitka::IconService& icons, const sitka::Theme& theme);

	  private:
		construction::LockedDoors lockedDoors;
		std::vector<Mark>		  marks; // the last call's, kept to reuse its storage
	};

} // namespace world_sim
