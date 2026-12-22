#include "RoomShadeRenderer.h"

#include "ItemViewDrawing.h"

#include <assets/ConstructionRegistry.h>

#include <cedar/primitives/Primitives.h>

namespace worldview {

	void RoomShadeRenderer::render(const RenderArgs& args) {
		drawn.clear();
		const assets::RoomShadeStyle& style = assets::ConstructionRegistry::Get().rendering().roomShade;
		if (style.fillAlpha <= 0.0F) {
			return;
		}
		cedar::Color shade = colorOf(style.color);
		shade.a = style.fillAlpha;
		for (const ecs::RoomDetectionSystem::RoomRecord& room : args.rooms) {
			const RoomFill* fill = args.fills.find(room.roomId);
			if (fill == nullptr || !fillInView(*fill, args.camera, args.viewportWidth, args.viewportHeight, args.pixelsPerMeter)) {
				continue;
			}
			if (drawn.empty()) {
				// What is still queued (the night) goes under the shade.
				cedar::Primitives::flush();
			}
			projectFill(*fill, args.camera, args.viewportWidth, args.viewportHeight, args.pixelsPerMeter, screenPoints);
			cedar::Primitives::drawTriangles({
				.vertices = screenPoints.data(),
				.indices = fill->mesh.indices.data(),
				.vertexCount = screenPoints.size(),
				.indexCount = fill->mesh.indices.size(),
				.color = shade,
				.id = "room-shade",
			});
			drawn.push_back({.roomId = room.roomId, .alpha = style.fillAlpha});
		}
		if (!drawn.empty()) {
			// The cover submits what is queued before its fills, but with reveal on it draws nothing.
			cedar::Primitives::flush();
		}
	}

} // namespace worldview
