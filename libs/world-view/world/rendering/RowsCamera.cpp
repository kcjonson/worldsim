#include "world/rendering/RowsCamera.h"

#include <fields/FieldStore.h>

#include <numbers>

namespace worldview {

	double rowRadians(const fields::RowAxes& rows) {
		return static_cast<double>(rows.rowMillidegrees) / fields::kMillidegreesPerDegree * std::numbers::pi / 180.0;
	}

	std::optional<RowsInView>
	rowsInView(const fields::RowAxes& rows, const geometry::Vec2i64& origin, float reachMeters, const assets::RenderFrame& frame) {
		const world::Footing		footing = frame.ground().footing(rows.frame);
		const glm::vec2				there = frame.meters(footing, fields::placeOf(rows, origin));
		const assets::VisibleBounds view = frame.visible(reachMeters);
		// A place on the planet's far side is infinitely far off, and in no view.
		const bool inView = there.x >= view.minX && there.x <= view.maxX && there.y >= view.minY && there.y <= view.maxY;
		if (!inView) {
			return std::nullopt;
		}

		// The camera has the turn, not the instance: the shader's sine and cosine would be pixels off at a large patch's end.
		const double	 turn = footing.turn + rowRadians(rows);
		const glm::dvec2 inMesh = world::ViewTurn(turn).toGround(glm::dvec2(frame.cameraPosition()) - glm::dvec2(there));
		return RowsInView{
			.origin = there,
			.camera = {
				.position = {static_cast<float>(inMesh.x), static_cast<float>(inMesh.y)},
				.zoom = frame.zoom(),
				.pixelsPerMeter = frame.pixelsPerMeter(),
				.turn = static_cast<float>(turn),
			},
		};
	}

} // namespace worldview
