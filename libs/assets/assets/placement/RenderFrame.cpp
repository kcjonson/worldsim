#include "RenderFrame.h"

#include "assets/TurnQuanta.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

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
		  drawnAxes(camera.drawnTurn()),
		  wholeAxes(camera.turn()),
		  leftoverAxes(camera.turn() - camera.drawnTurn()),
		  turnQuanta(turnQuantaFromRadians(static_cast<float>(camera.drawnTurn()))),
		  wholeTurn(static_cast<float>(camera.turn())),
		  leftover(static_cast<float>(std::remainder(camera.turn() - camera.drawnTurn(), 2.0 * std::numbers::pi))),
		  cameraGroundMeters(world::offset(anchorPoint, camera.center())),
		  cameraMeters(drawnAxes.toView(cameraGroundMeters)),
		  cameraZoom(camera.zoom()),
		  metersToPixels(pixelsPerMeter),
		  width(viewportWidth),
		  height(viewportHeight) {}

	glm::vec2 RenderFrame::groundOrigin(world::ChunkCoordinate chunk) const {
		return world::offset(anchorPoint, world::WorldPoint(chunk, glm::dvec2(0.0)));
	}

	glm::vec2 RenderFrame::meters(world::WorldPoint point) const {
		return drawnAxes.toView(world::offset(anchorPoint, point));
	}

	glm::vec2 RenderFrame::meters(world::ChunkCoordinate chunk, glm::vec2 inChunk) const {
		return drawnAxes.toView(groundOrigin(chunk) + inChunk);
	}

	cedar::Primitives::WorldCamera RenderFrame::cameraFrom(glm::vec2 origin) const {
		return {
			.position = {cameraMeters.x - origin.x, cameraMeters.y - origin.y}, .zoom = cameraZoom, .pixelsPerMeter = metersToPixels, .turn = leftover
		};
	}

	cedar::Primitives::WorldCamera RenderFrame::cameraOf(world::ChunkCoordinate chunk) const {
		const glm::vec2 origin = groundOrigin(chunk);
		return {
			.position = {cameraGroundMeters.x - origin.x, cameraGroundMeters.y - origin.y},
			.zoom = cameraZoom,
			.pixelsPerMeter = metersToPixels,
			.turn = wholeTurn
		};
	}

	VisibleBounds RenderFrame::shownAround(glm::vec2 center, const world::ViewTurn& turned, float margin) const {
		const float halfWidth = static_cast<float>(width) / scale() * 0.5F;
		const float halfHeight = static_cast<float>(height) / scale() * 0.5F;
		const auto	across = static_cast<float>(std::abs(turned.cosine));
		const auto	along = static_cast<float>(std::abs(turned.sine));
		const float reachX = halfWidth * across + halfHeight * along;
		const float reachY = halfHeight * across + halfWidth * along;
		return {center.x - reachX - margin, center.x + reachX + margin, center.y - reachY - margin, center.y + reachY + margin};
	}

	VisibleBounds RenderFrame::visible(float margin) const {
		return shownAround(cameraMeters, leftoverAxes, margin);
	}

	VisibleBounds RenderFrame::visibleIn(world::ChunkCoordinate chunk, float margin) const {
		return shownAround(cameraGroundMeters - groundOrigin(chunk), wholeAxes, margin);
	}

	VisibleBounds RenderFrame::boundsFrom(world::ChunkCoordinate chunk, const VisibleBounds& inChunk) const {
		return boxRound(inChunk, [&](glm::vec2 corner) { return meters(chunk, corner); });
	}

	cedar::Vec2 RenderFrame::toScreen(glm::vec2 frameMeters) const {
		const glm::vec2 fromCamera = leftoverAxes.toView(frameMeters - cameraMeters);
		return {
			fromCamera.x * scale() + static_cast<float>(width) * 0.5F,
			fromCamera.y * scale() + static_cast<float>(height) * 0.5F,
		};
	}

} // namespace assets
