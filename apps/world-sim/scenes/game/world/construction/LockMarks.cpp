#include "LockMarks.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <cedar/graphics/PrimitiveStyles.h>
#include <cedar/primitives/Primitives.h>
#include <construction/OpeningGeometry.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <theme/Tokens.h>
#include <world/coordinates/WorldPoint.h>
#include <world/rendering/ViewFrame.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cmath>
#include <cstdint>
#include <optional>

namespace world_sim {

	namespace {
		namespace tokens = ::theme::tokens::theme;

		// Over the visibility cover, under the other markers.
		constexpr std::int32_t kMarkKey = 95;
		constexpr float		   kLeastZoom = 10.0F; // farther out no door has one
		constexpr float		   kMarkUiPx = 10.0F;
		constexpr float		   kRimUiPx = 1.0F;

		// Where the mark's middle is, in metres on the screen from the doorway's middle on the ground, y down it.
		glm::vec2 fromTheDoorway(
			const LockMarks::View& view, const construction::Opening& door, const assets::OpeningTypeDef& type, glm::vec2 along, float markMeters
		) {
			const float wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
			const float lift = worldview::wallLiftFor(view.look, assets::GameViewConfig::Get().config());
			// Short walls show the leaf's top, as high as the wall's. Full height shows its face, unless the wall runs so far
			// up the screen that the face is narrower than the mark.
			if (view.look == worldview::WallLook::ShortWalls || type.widthMeters * std::abs(along.x) < markMeters) {
				return {0.0F, -wallHeight * lift};
			}
			const float halfThickness = static_cast<float>(construction::openingHalfThicknessMm(door)) / 1000.0F;
			// The face that shows is the one toward the bottom of the screen, square to the wall.
			const glm::vec2 outward = along.x >= 0.0F ? glm::vec2(-along.y, along.x) : glm::vec2(along.y, -along.x);
			return outward * halfThickness - glm::vec2(0.0F, type.headMeters * 0.5F * lift);
		}
	} // namespace

	const std::vector<LockMarks::Mark>& LockMarks::marksIn(const View& view) {
		marks.clear();
		if (view.camera.zoom() < kLeastZoom) {
			return marks;
		}
		lockedDoors.refresh(view.construction);
		if (lockedDoors.ids().empty()) {
			return marks;
		}
		const ecs::PlayerVisibilitySystem* gate = ecs::PlayerVisibilitySystem::gate(view.world);
		const float						   size = kMarkUiPx * view.uiScale;
		const float						   sizeMeters = size / view.camera.worldDistanceToScreen(1.0F, view.pixelsPerMeter);
		for (const construction::OpeningId id : lockedDoors.ids()) {
			const construction::Opening*	 door = view.construction.getOpening(id);
			const construction::WallSegment* wall = door != nullptr ? view.construction.getSegment(door->segment) : nullptr;
			const assets::OpeningTypeDef*	 type = door != nullptr ? assets::ConstructionRegistry::Get().getOpeningType(door->type) : nullptr;
			if (wall == nullptr || type == nullptr) {
				continue;
			}
			const world::WorldPoint middle = construction::openingMiddle(view.construction, *door);
			const worldview::ViewFrame frame(middle, view.camera.ground());
			const auto placeOf = [&](construction::VertexId vertex) { return frame.meters(view.construction.getVertex(vertex)->point); };
			const glm::vec2	  along = glm::normalize(placeOf(wall->v1) - placeOf(wall->v0));
			const cedar::Vec2 centre = view.camera.worldToScreen(
				frame.point(fromTheDoorway(view, *door, *type, along, sizeMeters)), view.viewportWidth, view.viewportHeight, view.pixelsPerMeter
			);
			if (centre.x < -size || centre.y < -size || centre.x > static_cast<float>(view.viewportWidth) + size ||
				centre.y > static_cast<float>(view.viewportHeight) + size) {
				continue;
			}
			if ((gate != nullptr && !gate->isSeen(middle)) || ecs::PlayerVisibilitySystem::showsDoorOpen(view.world, id)) {
				continue;
			}
			marks.push_back({.door = id, .centre = centre, .size = size});
		}
		return marks;
	}

	void LockMarks::render(const View& view, sitka::IconService& icons, const sitka::Theme& theme) {
		const cedar::Color		color = theme.get(tokens::color::textBright);
		const cedar::BoxShadow rim{.color = theme.get(tokens::color::bgVoid), .blur = 0.0F, .spread = kRimUiPx * view.uiScale};
		for (const Mark& mark : marksIn(view)) {
			const std::optional<cedar::FontRenderer::GlyphQuad> lock = icons.quad(
				"lock", glm::vec2(mark.centre.x, mark.centre.y) - glm::vec2(mark.size * 0.5F), mark.size, glm::vec4(color.r, color.g, color.b, color.a)
			);
			if (lock.has_value()) {
				cedar::Primitives::drawGlyphShadow(&*lock, 1, rim, kMarkKey);
				cedar::Primitives::drawGlyphs(&*lock, 1, kMarkKey);
			}
		}
	}

} // namespace world_sim
