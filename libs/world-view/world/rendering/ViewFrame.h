#pragma once

// ViewFrame - metres from a place of its own along the screen's axes, x right and y down, for a view that stands turned
// against the ground. What draws upright, and what is drawn for one direction of the screen, is laid out, sorted, and hit
// in these. The render frame has the same axes (assets::RenderFrame), so records measured from a chunk's corner here go
// into it shifted by that corner's place there.
//
// A side, a heading, or an item's turn is that of a thing standing at the frame's subject: at() gives the frame for a
// thing standing somewhere else, measured from the same place.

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
		/// `ground` is the camera's (world::WorldCamera::ground).
		explicit ViewFrame(world::WorldPoint origin, world::GroundTurn ground = {});

		/// The frame for what stands at `subject`.
		[[nodiscard]] ViewFrame at(world::WorldPoint subject) const;

		[[nodiscard]] world::WorldPoint		 origin() const { return originPoint; }
		[[nodiscard]] const world::GroundTurn& turns() const { return ground; }
		[[nodiscard]] const world::ViewTurn& axes() const { return turned; }

		[[nodiscard]] glm::vec2 meters(world::WorldPoint point) const { return ground.meters(originPoint, point); }
		/// The same place along the ground's own axes, x east and y south.
		[[nodiscard]] glm::vec2			onGround(world::WorldPoint point) const { return world::offset(originPoint, point); }
		[[nodiscard]] world::WorldPoint point(glm::vec2 meters) const { return ground.place(originPoint, glm::dvec2(meters)); }

		/// A turn on the ground as the view has it: a heading in radians, not wrapped, and a placed item's quanta. An item
		/// is laid for the whole redraw steps in the subject's turn, and drawn turned by the rest, itemRest() radians.
		[[nodiscard]] float	   heading(float groundRadians) const { return groundRadians + turnRadians; }
		[[nodiscard]] float	   itemRest() const { return restRadians; }
		[[nodiscard]] uint32_t itemTurn(uint32_t groundQuanta) const { return (groundQuanta + laidQuanta) % assets::kTurnQuantaPerTurn; }
		[[nodiscard]] uint32_t itemTurnOf(float groundRadians) const { return itemTurn(assets::turnQuantaFromRadians(groundRadians)); }
		/// The side of a four-sided sprite nearest the way it faces.
		[[nodiscard]] ecs::CardinalDirection facing(ecs::CardinalDirection onGround) const;

	  private:
		world::WorldPoint originPoint;
		void face(double radians);

		world::GroundTurn ground;
		world::ViewTurn	  turned; // the subject's turn, and the same in radians
		float			  turnRadians = 0.0F;
		uint32_t		  laidQuanta = 0;
		float			  restRadians = 0.0F;
	};

} // namespace worldview
