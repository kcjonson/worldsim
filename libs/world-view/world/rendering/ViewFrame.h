#pragma once

// ViewFrame - metres from a place of its own along the screen's axes, x right and y down, for a view that stands turned
// against the ground. What draws upright, and what is drawn for one direction of the screen, is laid out, sorted, and hit
// in these. The render frame has the same axes (assets::RenderFrame), so records measured from a chunk's corner here go
// into it shifted by that corner's place there.

#include <assets/TurnQuanta.h>
#include <ecs/components/FacingDirection.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>

namespace worldview {

	class ViewFrame {
	  public:
		ViewFrame() = default;
		/// `drawnTurn` is the camera's (world::WorldCamera::drawnTurn), in radians.
		explicit ViewFrame(world::WorldPoint origin, double drawnTurn = 0.0);

		[[nodiscard]] world::WorldPoint		 origin() const { return originPoint; }
		[[nodiscard]] const world::ViewTurn& axes() const { return turned; }

		[[nodiscard]] glm::vec2 meters(world::WorldPoint point) const { return turned.toView(onGround(point)); }
		/// The same place along the ground's own axes, x east and y south.
		[[nodiscard]] glm::vec2			onGround(world::WorldPoint point) const { return world::offset(originPoint, point); }
		[[nodiscard]] world::WorldPoint point(glm::vec2 meters) const { return originPoint + turned.toGround(meters); }

		/// A turn on the ground as the view has it: a heading in radians, not wrapped, and a placed item's quanta.
		[[nodiscard]] float	   heading(float groundRadians) const { return groundRadians + turnRadians; }
		[[nodiscard]] uint32_t itemTurn(uint32_t groundQuanta) const { return (groundQuanta + turnQuanta) % assets::kTurnQuantaPerTurn; }
		[[nodiscard]] uint32_t itemTurnOf(float groundRadians) const { return itemTurn(assets::turnQuantaFromRadians(groundRadians)); }
		/// The side of a four-sided sprite nearest the way it faces.
		[[nodiscard]] ecs::CardinalDirection facing(ecs::CardinalDirection onGround) const;

	  private:
		world::WorldPoint originPoint;
		world::ViewTurn	  turned;
		float			  turnRadians = 0.0F;
		uint32_t		  turnQuanta = 0;
	};

} // namespace worldview
