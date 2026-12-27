#pragma once

// RoomOverlay - scene-owned world-space overlay that makes detected rooms
// visible. When toggled on, it draws a translucent tint, an edge outline, and
// the room name for every record RoomDetectionSystem holds. A room is its outer
// ring minus its holes, so the tint skips the rooms inside it and every floor is
// tinted once; the outline traces the holes too.
//
// The tint's triangles come from the scene's RoomFillCache, which the enclosed
// shade draws from too; the overlay reads it and never syncs it.
//
// Drawn with the overlays after the world, over everything in it, the enclosed
// shade and the player visibility cover included. Off by default; GameScene flips
// it with a hotkey.

#include <ecs/systems/RoomDetectionSystem.h>
#include <cedar/math/Types.h>
#include <world/camera/WorldCamera.h>
#include <world/rendering/RoomFillCache.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace world_sim {

	class RoomOverlay {
	  public:
		struct Args {
			world::WorldCamera*				 camera;
			ecs::RoomDetectionSystem*		 roomDetection;
			const worldview::RoomFillCache* fills;
		};

		RoomOverlay() = default;
		explicit RoomOverlay(const Args& args);

		void			   setActive(bool value) { active = value; }
		[[nodiscard]] bool isActive() const { return active; }

		/// Read the click in each building's frame and hit-test it against the live rooms,
		/// holes included, so a click in a room in a room picks the inner room.
		/// Returns the hit roomId, or nullopt on a miss. Inverts the same camera
		/// projection render() uses.
		[[nodiscard]] std::optional<std::uint64_t> handleClick(float screenX, float screenY, int viewportW, int viewportH) const;

		/// The room to draw with the gold selected highlight. 0 (the monotonic-id
		/// sentinel) means none; the GameScene pushes the current selection here.
		void setSelectedRoom(std::uint64_t roomId) { selectedRoomId = roomId; }

		/// Draw every current room (tint + outline + name) in world space, with a
		/// brighter fill + gold outline on the selected room, the names sized in ui px,
		/// `uiScale` logical px each. No-op when inactive.
		void render(int viewportW, int viewportH, float uiScale);

	  private:
		world::WorldCamera*				camera = nullptr;
		ecs::RoomDetectionSystem*		roomDetection = nullptr;
		const worldview::RoomFillCache* fills = nullptr;

		bool		  active = false;
		std::uint64_t selectedRoomId = 0; // 0 = none; roomIds are monotonic from 1

		std::vector<cedar::Vec2> screenPoints; // reused each frame

		static constexpr float kPixelsPerMeter = 8.0F;
	};

} // namespace world_sim
