#pragma once

// The render frame (docs/technical/world-coordinates.md section 7): a rendered frame is drawn in a frame anchored at
// the camera's chunk, so every float handed to cedar is small wherever the camera is. Cached data holds coordinates
// from an origin of its own (its chunk's corner) and is drawn shifted by that origin's place in the frame, worked out
// in whole chunks with integers and then narrowed.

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

		/// The camera's centre, under a chunk from the anchor.
		[[nodiscard]] glm::vec2 cameraPosition() const { return cameraMeters; }
		[[nodiscard]] float		zoom() const { return cameraZoom; }
		[[nodiscard]] float		pixelsPerMeter() const { return metersToPixels; }
		/// Screen pixels a metre.
		[[nodiscard]] float scale() const { return metersToPixels * cameraZoom; }
		[[nodiscard]] int	viewportWidth() const { return width; }
		[[nodiscard]] int	viewportHeight() const { return height; }

		/// A point in the frame, the short way round.
		[[nodiscard]] glm::vec2 meters(world::WorldPoint point) const;

		/// A chunk's south-west corner in the frame: a whole number of chunks.
		[[nodiscard]] glm::vec2 origin(world::ChunkCoordinate chunk) const;

		/// The play frame's zero (section 13), the origin of the data that has not moved to points yet.
		[[nodiscard]] glm::vec2 playOrigin() const { return playZero; }

		/// The camera for data in the frame, and for data measured from `origin` (a place in the frame).
		[[nodiscard]] cedar::Primitives::WorldCamera camera() const { return cameraFrom({0.0F, 0.0F}); }
		[[nodiscard]] cedar::Primitives::WorldCamera cameraFrom(glm::vec2 origin) const;

		/// What the screen shows, in the frame, padded by `margin` metres.
		[[nodiscard]] VisibleBounds visible(float margin) const;

		/// Where a place in the frame is on the screen.
		[[nodiscard]] cedar::Vec2 toScreen(glm::vec2 frameMeters) const;

	  private:
		world::ChunkCoordinate anchorChunk;
		world::WorldPoint	   anchorPoint;
		glm::vec2			   cameraMeters{0.0F, 0.0F};
		glm::vec2			   playZero{0.0F, 0.0F};
		float				   cameraZoom = 1.0F;
		float				   metersToPixels = 1.0F;
		int					   width = 0;
		int					   height = 0;
	};

} // namespace assets
