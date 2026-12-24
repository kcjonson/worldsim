#pragma once

// The render frame (docs/technical/world-coordinates.md section 7): a rendered frame is drawn in a frame anchored at
// the camera's chunk, so every float handed to cedar is small wherever the camera is.
//
// Its axes are the screen's, x right and y down: an upright placed in it stands up, and a larger y is nearer the viewer.
// Every place is in it where it is on the ground. What lies along axes of its own (a chunk, a structure, an item) stands
// turned in it by that thing's own turn (world::GroundTurn): a wall or an item laid for a turn draws turned by the rest.
//
// Cached data holds coordinates of its own: metres from its chunk's corner, along the chunk's axes. It never changes as
// the view turns, and draws with the chunk's camera (cameraOf), which carries the chunk's turn.

#include "assets/placement/DrawBound.h"
#include "world/camera/WorldCamera.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <cedar/math/Types.h>
#include <cedar/primitives/WorldCamera.h>

#include <glm/vec2.hpp>

namespace assets {

	class RenderFrame {
	  public:
		RenderFrame(const world::WorldCamera& camera, int viewportWidth, int viewportHeight, float pixelsPerMeter);

		[[nodiscard]] world::ChunkCoordinate anchor() const { return anchorChunk; }

		/// The camera's centre, under a chunk's diagonal from the anchor.
		[[nodiscard]] glm::vec2 cameraPosition() const { return cameraMeters; }
		[[nodiscard]] float		zoom() const { return cameraZoom; }
		[[nodiscard]] float		pixelsPerMeter() const { return metersToPixels; }
		/// Screen pixels a metre.
		[[nodiscard]] float scale() const { return metersToPixels * cameraZoom; }
		[[nodiscard]] int	viewportWidth() const { return width; }
		[[nodiscard]] int	viewportHeight() const { return height; }

		/// How every place stands turned in the frame.
		[[nodiscard]] const world::GroundTurn& ground() const { return groundTurn; }
		/// A chunk's turn, and the same from its axes to the frame's. An upright drawn with the chunk's camera takes the
		/// turn off its rotation.
		[[nodiscard]] float			  turnOf(world::ChunkCoordinate chunk) const { return static_cast<float>(groundTurn.of(chunk)); }
		[[nodiscard]] world::ViewTurn axesOf(world::ChunkCoordinate chunk) const { return world::ViewTurn(groundTurn.of(chunk)); }

		/// `turn` as a thing reaching `reachMeters` from its place is drawn: none while no part of it moves by half a
		/// pixel, so an edge level or upright on the screen stays so, with no step creeping along it as the view pans.
		[[nodiscard]] float seenTurn(double turn, float reachMeters) const;

		/// A point in the frame, the short way round.
		[[nodiscard]] glm::vec2 meters(world::WorldPoint point) const;
		/// A place given from a chunk's corner along its axes.
		[[nodiscard]] glm::vec2 meters(world::ChunkCoordinate chunk, glm::vec2 inChunk) const;

		/// A chunk's north-west corner in the frame.
		[[nodiscard]] glm::vec2 origin(world::ChunkCoordinate chunk) const;

		/// The camera for data in the frame, and for data measured from `origin` (a place in the frame) along its axes.
		[[nodiscard]] cedar::Primitives::WorldCamera camera() const { return cameraFrom({0.0F, 0.0F}); }
		[[nodiscard]] cedar::Primitives::WorldCamera cameraFrom(glm::vec2 origin) const;
		/// The camera for data measured from a chunk's corner along its axes.
		[[nodiscard]] cedar::Primitives::WorldCamera cameraOf(world::ChunkCoordinate chunk) const;

		/// What the screen shows, in the frame, padded by `margin` metres: the upright box round it.
		[[nodiscard]] VisibleBounds visible(float margin) const;
		/// Whether a place is on the screen or within `margin` metres of it.
		[[nodiscard]] bool shows(world::WorldPoint place, float margin) const;
		/// What the screen shows along a chunk's axes, from its corner.
		[[nodiscard]] VisibleBounds visibleIn(world::ChunkCoordinate chunk, float margin) const;

		/// The box in the frame round a box along a chunk's axes, from its corner.
		[[nodiscard]] VisibleBounds boundsFrom(world::ChunkCoordinate chunk, const VisibleBounds& inChunk) const;

		/// Where a place in the frame is on the screen.
		[[nodiscard]] cedar::Vec2 toScreen(glm::vec2 frameMeters) const;

	  private:
		world::ChunkCoordinate anchorChunk;
		world::WorldPoint	   anchorPoint;
		world::GroundTurn	   groundTurn;
		glm::vec2			   cameraMeters{0.0F, 0.0F};
		float				   cameraZoom = 1.0F;
		float				   metersToPixels = 1.0F;
		int					   width = 0;
		int					   height = 0;
	};

} // namespace assets
