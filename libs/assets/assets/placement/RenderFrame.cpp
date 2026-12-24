#include "RenderFrame.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace assets {

	namespace {
		/// The upright box round `box` with each corner taken through `place`.
		template <typename Place>
		VisibleBounds boxRound(const VisibleBounds& box, const Place& place) {
			const std::array<glm::vec2, 4> corners{
				place(glm::vec2(box.minX, box.minY)), place(glm::vec2(box.maxX, box.minY)), place(glm::vec2(box.maxX, box.maxY)),
				place(glm::vec2(box.minX, box.maxY))
			};
			VisibleBounds round{corners[0].x, corners[0].x, corners[0].y, corners[0].y};
			for (const glm::vec2& corner : corners) {
				round = {
					std::min(round.minX, corner.x), std::max(round.maxX, corner.x), std::min(round.minY, corner.y), std::max(round.maxY, corner.y)
				};
			}
			return round;
		}
	} // namespace

	RenderFrame::RenderFrame(const world::WorldCamera& camera, int viewportWidth, int viewportHeight, float pixelsPerMeter)
		: anchorChunk(camera.center().chunk()),
		  anchorPoint(anchorChunk, glm::dvec2(0.0)),
		  groundTurn(camera.ground()),
		  anchorFromMiddle(groundTurn.footing(anchorChunk).meters(anchorPoint)),
		  cameraMeters(groundTurn.flat() ? groundTurn.meters(anchorPoint, camera.center()) : glm::vec2(-anchorFromMiddle)),
		  cameraZoom(camera.zoom()),
		  metersToPixels(pixelsPerMeter),
		  width(viewportWidth),
		  height(viewportHeight) {}

	glm::vec2 RenderFrame::meters(world::WorldPoint point) const {
		return groundTurn.flat() ? groundTurn.meters(anchorPoint, point) : meters(groundTurn.footing(point), point);
	}

	glm::vec2 RenderFrame::meters(const world::Footing& footing, world::WorldPoint point) const {
		return groundTurn.flat() ? groundTurn.meters(anchorPoint, point) : glm::vec2(footing.meters(point) - anchorFromMiddle);
	}

	glm::vec2 RenderFrame::meters(world::ChunkCoordinate chunk, glm::vec2 inChunk) const {
		const world::Footing footing = groundTurn.footing(chunk);
		return meters(footing, world::WorldPoint(chunk, glm::dvec2(0.0))) + footing.axes.toView(inChunk);
	}

	glm::vec2 RenderFrame::origin(world::ChunkCoordinate chunk) const {
		return meters(groundTurn.footing(chunk), world::WorldPoint(chunk, glm::dvec2(0.0)));
	}

	cedar::Primitives::WorldCamera RenderFrame::cameraFrom(glm::vec2 origin) const {
		return {.position = {cameraMeters.x - origin.x, cameraMeters.y - origin.y}, .zoom = cameraZoom, .pixelsPerMeter = metersToPixels};
	}

	cedar::Primitives::WorldCamera RenderFrame::cameraOf(world::ChunkCoordinate chunk) const {
		const world::Footing footing = groundTurn.footing(chunk);
		const glm::vec2		 corner = meters(footing, world::WorldPoint(chunk, glm::dvec2(0.0)));
		const glm::vec2		 inChunk = footing.axes.toGround(cameraMeters - corner);
		return {.position = {inChunk.x, inChunk.y}, .zoom = cameraZoom, .pixelsPerMeter = metersToPixels, .turn = static_cast<float>(footing.turn)};
	}

	VisibleBounds RenderFrame::visible(float margin) const {
		const float halfWidth = static_cast<float>(width) / scale() * 0.5F;
		const float halfHeight = static_cast<float>(height) / scale() * 0.5F;
		return {
			cameraMeters.x - halfWidth - margin, cameraMeters.x + halfWidth + margin, cameraMeters.y - halfHeight - margin, cameraMeters.y + halfHeight + margin
		};
	}

	bool RenderFrame::shows(world::WorldPoint place, float margin) const {
		const glm::vec2		there = meters(place);
		const VisibleBounds view = visible(margin);
		return there.x >= view.minX && there.x <= view.maxX && there.y >= view.minY && there.y <= view.maxY;
	}

	VisibleBounds RenderFrame::visibleIn(world::ChunkCoordinate chunk, float margin) const {
		const world::Footing footing = groundTurn.footing(chunk);
		const glm::vec2		 corner = meters(footing, world::WorldPoint(chunk, glm::dvec2(0.0)));
		const VisibleBounds	 shown = boxRound(visible(0.0F), [&](glm::vec2 inFrame) { return footing.axes.toGround(inFrame - corner); });
		return {shown.minX - margin, shown.maxX + margin, shown.minY - margin, shown.maxY + margin};
	}

	VisibleBounds RenderFrame::boundsFrom(world::ChunkCoordinate chunk, const VisibleBounds& inChunk) const {
		const world::Footing footing = groundTurn.footing(chunk);
		const glm::vec2		 origin = meters(footing, world::WorldPoint(chunk, glm::dvec2(0.0)));
		return boxRound(inChunk, [&](glm::vec2 corner) { return origin + footing.axes.toView(corner); });
	}

	cedar::Vec2 RenderFrame::toScreen(glm::vec2 frameMeters) const {
		const glm::vec2 fromCamera = frameMeters - cameraMeters;
		return {
			fromCamera.x * scale() + static_cast<float>(width) * 0.5F,
			fromCamera.y * scale() + static_cast<float>(height) * 0.5F,
		};
	}

} // namespace assets
