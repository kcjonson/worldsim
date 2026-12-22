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
			projectFill(*fill, args.camera, args.viewportWidth, args.viewportHeight, args.pixelsPerMeter, screenPoints);
			cedar::Primitives::drawTriangles({
				.vertices = screenPoints.data(),
				.indices = fill->mesh.indices.data(),
				.vertexCount = screenPoints.size(),
				.indexCount = fill->mesh.indices.size(),
				.color = shade,
				.id = "room-shade",
				.key = kRoomShadeKey,
			});
			drawn.push_back({.roomId = room.roomId, .alpha = style.fillAlpha});
		}
	}

} // namespace worldview
