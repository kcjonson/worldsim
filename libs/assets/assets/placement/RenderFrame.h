#pragma once

// The render frame (docs/technical/world-coordinates.md section 7): a rendered frame is drawn in a frame anchored at
// the camera's chunk, so every float handed to cedar is small wherever the camera is.
//
// Its axes are the screen's, x right and y down, at the camera's drawnTurn(): an upright placed in it stands up, a larger
// y is nearer the viewer, and a wall or an item drawn for that turn goes in as it is. What the view has turned since is
// leftoverTurn(), which the frame's cameras add, so every place is where it is on the ground at the turn itself.
//
// Cached data holds coordinates of its own: metres from its chunk's corner, along the chunk's axes. It never changes as
// the view turns, and draws with the chunk's camera (cameraOf), which carries the whole turn.

#include "assets/placement/DrawBound.h"
#include "world/camera/WorldCamera.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <cedar/math/Types.h>
#include <cedar/primitives/WorldCamera.h>

#include <glm/vec2.hpp>

#include <cstdint>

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

		/// The turn from the ground's axes to the frame's.
		[[nodiscard]] const world::ViewTurn& axes() const { return drawnAxes; }
		/// The same in an item's turn quanta: an item standing at k quanta on the ground stands at k plus this in the frame.
		[[nodiscard]] uint32_t drawnTurnQuanta() const { return turnQuanta; }
		/// The view's turn against the ground, and what is left of it past the frame's axes, in radians. An upright drawn
		/// with a camera of the frame takes the leftover off its rotation, and one drawn with a chunk's camera the whole.
		[[nodiscard]] float turn() const { return wholeTurn; }
		[[nodiscard]] float leftoverTurn() const { return leftover; }

		/// A point in the frame, the short way round.
		[[nodiscard]] glm::vec2 meters(world::WorldPoint point) const;
		/// A place given from a chunk's corner along its axes.
		[[nodiscard]] glm::vec2 meters(world::ChunkCoordinate chunk, glm::vec2 inChunk) const;

		/// A chunk's north-west corner in the frame.
		[[nodiscard]] glm::vec2 origin(world::ChunkCoordinate chunk) const { return meters(chunk, {0.0F, 0.0F}); }

		/// The camera for data in the frame, and for data measured from `origin` (a place in the frame) along its axes.
		[[nodiscard]] cedar::Primitives::WorldCamera camera() const { return cameraFrom({0.0F, 0.0F}); }
		[[nodiscard]] cedar::Primitives::WorldCamera cameraFrom(glm::vec2 origin) const;
		/// The camera for data measured from a chunk's corner along its axes.
		[[nodiscard]] cedar::Primitives::WorldCamera cameraOf(world::ChunkCoordinate chunk) const;

		/// The two parts of cameraOf's position, for the pass that draws a chunk itself: a chunk's corner and the camera
		/// from the anchor's corner, along the ground's axes.
		[[nodiscard]] glm::vec2 groundOrigin(world::ChunkCoordinate chunk) const;
		[[nodiscard]] glm::vec2 cameraOnGround() const { return cameraGroundMeters; }

		/// What the screen shows, in the frame, padded by `margin` metres: the upright box round it.
		[[nodiscard]] VisibleBounds visible(float margin) const;
		/// The same along a chunk's axes, from its corner.
		[[nodiscard]] VisibleBounds visibleIn(world::ChunkCoordinate chunk, float margin) const;

		/// The box in the frame round a box along a chunk's axes, from its corner.
		[[nodiscard]] VisibleBounds boundsFrom(world::ChunkCoordinate chunk, const VisibleBounds& inChunk) const;

		/// Where a place in the frame is on the screen.
		[[nodiscard]] cedar::Vec2 toScreen(glm::vec2 frameMeters) const;

	  private:
		[[nodiscard]] VisibleBounds shownAround(glm::vec2 center, const world::ViewTurn& turned, float margin) const;

		world::ChunkCoordinate anchorChunk;
		world::WorldPoint	   anchorPoint;
		world::ViewTurn		   drawnAxes;
		world::ViewTurn		   wholeAxes;
		world::ViewTurn		   leftoverAxes;
		uint32_t			   turnQuanta = 0;
		float				   wholeTurn = 0.0F;
		float				   leftover = 0.0F;
		glm::vec2			   cameraGroundMeters{0.0F, 0.0F};
		glm::vec2			   cameraMeters{0.0F, 0.0F};
		float				   cameraZoom = 1.0F;
		float				   metersToPixels = 1.0F;
		int					   width = 0;
		int					   height = 0;
	};

} // namespace assets
