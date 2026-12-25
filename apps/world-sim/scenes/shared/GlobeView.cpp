#include "GlobeView.h"

#include <sitka/Drag.h>
#include <cedar/utils/Log.h>
#include <cedar/utils/ResourcePath.h>

#include <algorithm>
#include <string>

namespace world_sim {

void GlobeView::chooseMinDistance(uint32_t n) {
	// Pick the closest orbit so a single tile can reach ~kTargetPx on a 1080p view.
	// Pixels-per-tile is monotone in distance; solve for that at h=1080.
	// Closed form: pxPerTile = (1.1/n)/(d-1) * (h/fovRad); set = kTargetPx.
	constexpr float kTargetPx = 100.0f; // biggest a single hex gets on screen
	constexpr float kFovRad = 45.0f * 3.14159265f / 180.0f;
	float h = 1080.0f;
	float gap = (1.1f / static_cast<float>(n)) * (h / kFovRad) / kTargetPx;
	camera.setMinDistance(1.0f + gap);
}

void GlobeView::setWorld(std::shared_ptr<const worldgen::GeneratedWorld> world) {
	currentWorld = std::move(world);
	if (!currentWorld || !currentWorld->grid) {
		return;
	}

	if (builtGrid != currentWorld->grid.get()) {
		uint32_t subdiv = currentWorld->grid->subdivision();
		mesh.build(subdiv, *currentWorld->grid);
		colorizer.init(subdiv);
		chooseMinDistance(subdiv);
		builtGrid = currentWorld->grid.get();

		if (!renderer.isReady()) {
			const std::string shaderDir = cedar::findResourceString("shaders");
			if (!renderer.init(shaderDir.c_str(), 256, 256)) {
				LOG_ERROR(Game, "GlobeView: planet renderer init failed");
				builtGrid = nullptr;
				return;
			}
		}
		LOG_INFO(Game, "GlobeView: globe mesh ready (n=%u)", subdiv);
	}

	refreshColors();
}

void GlobeView::refreshColors() {
	if (currentWorld && colorizer.isReady()) {
		colorizer.requestBake(currentWorld, mode, pool);
	}
}

void GlobeView::setColorMode(planetview::ColorMode newMode) {
	mode = newMode;
	refreshColors();
}

void GlobeView::cycleColorMode() {
	int next = (static_cast<int>(mode) + 1) % static_cast<int>(planetview::ColorMode::Count);
	setColorMode(static_cast<planetview::ColorMode>(next));
}

bool GlobeView::isReady() const {
	return builtGrid != nullptr && mesh.isBuilt() && renderer.isReady() && colorizer.isReady();
}

void GlobeView::fitDisc(const cedar::Rect& rect, float fill) {
	if (zoomed || rect.width <= 0.0F || rect.height <= 0.0F) {
		return;
	}
	camera.setDistance(planetview::OrbitCamera::distanceToFill(fill, rect.width / rect.height));
}

void GlobeView::render(const cedar::Rect& rect, const cedar::Viewport& window, float alpha) {
	if (!isReady()) {
		return;
	}

	const float scale = window.pixelRatio();
	int px = static_cast<int>(rect.x * scale);
	int py = static_cast<int>(rect.y * scale);
	int pw = static_cast<int>(rect.width * scale);
	int ph = static_cast<int>(rect.height * scale);
	if (pw <= 0 || ph <= 0) return;

	// Pump async base-tier color uploads for the current view.
	colorizer.uploadPending();

	// GL viewport origin is bottom-left; UI rect origin is top-left
	renderer.render(mesh, colorizer,
	                currentWorld ? currentWorld->grid->subdivision() : 0,
	                camera,
	                {.x = px, .y = window.framebufferHeight - py - ph, .width = pw, .height = ph,
	                 .windowWidth = window.framebufferWidth, .windowHeight = window.framebufferHeight},
	                alpha);
}

bool GlobeView::handleInput(sitka::PointerEvent& event, const cedar::Rect& rect, bool cycleOnRightClick) {
	if (!isReady()) return false;

	switch (event.type) {
		case sitka::PointerEvent::Type::Down:
			if (!contains(rect, event.screen))
				break;
			if (event.button == sitka::MouseButton::Left) {
				camera.hold();
				pressPoint = event.screen;
				pressed = true;
				turned = false;
				event.consume();
				return true;
			}
			if (event.button == sitka::MouseButton::Right && cycleOnRightClick) {
				camera.markInteracted(); // a globe interaction: stop the reveal spin
				cycleColorMode();
				event.consume();
				return true;
			}
			break;

		case sitka::PointerEvent::Type::Move:
			if (!pressed) {
				break;
			}
			if (turned) {
				camera.drag(event.screen.x, event.screen.y);
			} else {
				const cedar::Vec2 travel = event.screen - pressPoint;
				if (travel.x * travel.x + travel.y * travel.y > sitka::kDragThreshold * sitka::kDragThreshold) {
					camera.beginDrag(event.screen.x, event.screen.y);
					turned = true;
				}
			}
			return true;

		case sitka::PointerEvent::Type::Up:
		case sitka::PointerEvent::Type::Cancel:
			if (pressed && (event.button == sitka::MouseButton::Left || event.type == sitka::PointerEvent::Type::Cancel)) {
				if (turned) {
					camera.endDrag();
				}
				pressed = false;
				event.consume();
				return true;
			}
			break;

		case sitka::PointerEvent::Type::Wheel:
			// ui's wheel is px of content, positive down; the camera's is notches, positive in. Shift moves a plain wheel to x,
			// so x counts only then: a sideways swipe alone isn't a zoom.
			if (contains(rect, event.screen)) {
				const bool shift = (event.mods & sitka::ModShift) != 0;
				camera.scroll(-(shift ? event.wheel.x + event.wheel.y : event.wheel.y) / 48.0F);
				zoomed = true;
				event.consume();
				return true;
			}
			break;

		default:
			break;
	}
	return false;
}

std::optional<worldgen::LatLon> GlobeView::pick(cedar::Vec2 pos, const cedar::Rect& rect) const {
	if (!isReady() || !contains(rect, pos) || rect.width <= 0.0F || rect.height <= 0.0F) {
		return std::nullopt;
	}
	float aspect = rect.width / rect.height;
	float ndcX = ((pos.x - rect.x) / rect.width) * 2.0F - 1.0F;
	float ndcY = -((pos.y - rect.y) / rect.height) * 2.0F + 1.0F;
	return planetview::pick(camera, aspect, ndcX, ndcY);
}

bool GlobeView::projectLatLon(worldgen::LatLon site, const cedar::Rect& rect,
                              float& outX, float& outY) const {
	if (!isReady() || rect.height <= 0.0F) return false;
	float aspect = rect.width / rect.height;
	glm::vec3 unitPos = planetview::latLonToUnitSphere(site);
	// A point on the unit sphere faces the camera only when the camera lies above its tangent plane.
	if (glm::dot(unitPos, camera.position()) <= 1.0F) return false;
	float localX = 0.0F;
	float localY = 0.0F;
	if (!planetview::projectToScreen(unitPos, camera, aspect,
	                                 static_cast<int>(rect.width), static_cast<int>(rect.height),
	                                 localX, localY)) {
		return false;
	}
	outX = rect.x + localX;
	outY = rect.y + localY;
	return true;
}

std::vector<cedar::Vec2> GlobeView::groundRoundPole(bool north, double meters, const cedar::Rect& rect) const {
	std::vector<cedar::Vec2> outline;
	if (!isReady() || rect.height <= 0.0F) {
		return outline;
	}
	const float aspect = rect.width / rect.height;
	for (const glm::vec3& corner : planetview::groundRoundPole(north, meters / currentWorld->derived.planetRadiusMeters, camera.position())) {
		cedar::Vec2 at{};
		if (planetview::projectToScreen(corner, camera, aspect, static_cast<int>(rect.width), static_cast<int>(rect.height), at.x, at.y)) {
			outline.emplace_back(rect.x + at.x, rect.y + at.y);
		}
	}
	return outline;
}

} // namespace world_sim
