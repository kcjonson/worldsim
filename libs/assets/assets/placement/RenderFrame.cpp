#include "RenderFrame.h"

namespace assets {

	RenderFrame::RenderFrame(const world::WorldCamera& camera, int viewportWidth, int viewportHeight, float pixelsPerMeter)
		: anchorChunk(camera.center().chunk()),
		  anchorPoint(anchorChunk, glm::dvec2(0.0)),
		  cameraMeters(world::offset(anchorPoint, camera.center())),
		  playZero(world::offset(anchorPoint, world::WorldPoint{})),
		  cameraZoom(camera.zoom()),
		  metersToPixels(pixelsPerMeter),
		  width(viewportWidth),
		  height(viewportHeight) {}

	glm::vec2 RenderFrame::meters(world::WorldPoint point) const {
		return world::offset(anchorPoint, point);
	}

	glm::vec2 RenderFrame::origin(world::ChunkCoordinate chunk) const {
		return world::offset(anchorPoint, world::WorldPoint(chunk, glm::dvec2(0.0)));
	}

	cedar::Primitives::WorldCamera RenderFrame::cameraFrom(glm::vec2 origin) const {
		return {.position = {cameraMeters.x - origin.x, cameraMeters.y - origin.y}, .zoom = cameraZoom, .pixelsPerMeter = metersToPixels};
	}

	VisibleBounds RenderFrame::visible(float margin) const {
		const float halfWidth = static_cast<float>(width) / scale() * 0.5F;
		const float halfHeight = static_cast<float>(height) / scale() * 0.5F;
		return {
			cameraMeters.x - halfWidth - margin,
			cameraMeters.x + halfWidth + margin,
			cameraMeters.y - halfHeight - margin,
			cameraMeters.y + halfHeight + margin,
		};
	}

	cedar::Vec2 RenderFrame::toScreen(glm::vec2 frameMeters) const {
		return {
			(frameMeters.x - cameraMeters.x) * scale() + static_cast<float>(width) * 0.5F,
			(frameMeters.y - cameraMeters.y) * scale() + static_cast<float>(height) * 0.5F,
		};
	}

} // namespace assets
