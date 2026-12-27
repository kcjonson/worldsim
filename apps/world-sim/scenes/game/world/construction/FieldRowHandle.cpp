#include "FieldRowHandle.h"

#include "RowDirection.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <polygon/Region.h>

#include <cedar/primitives/Primitives.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

namespace world_sim {

	namespace {

		// Over the world, with the selection's outline.
		constexpr int kHandleKey = 100;

	} // namespace

	FieldRowHandle::FieldRowHandle(const fields::FieldStore& fields)
		: store(fields) {}

	void FieldRowHandle::toggle(fields::FieldId field) {
		letGo();
		on = on == field ? fields::kInvalidField : field;
		otherEnd = false;
		middle.reset();
	}

	void FieldRowHandle::keepOn(fields::FieldId selected) {
		if (on != fields::kInvalidField && on != selected) {
			toggle(on);
		}
	}

	bool FieldRowHandle::press(const View& view, cedar::Vec2 pointer) {
		const fields::Field* field = onField();
		if (field == nullptr) {
			return false;
		}
		const float radius = assets::ConstructionRegistry::Get().rendering().field.rowHandleRadiusPx;
		if (glm::distance(shown(*field, view).grip, pointer) > radius) {
			return false;
		}
		pressedAt = pointer;
		moved = false;
		dropped = false;
		return true;
	}

	void FieldRowHandle::drag(const View& view, cedar::Vec2 pointer, bool freeform) {
		const fields::Field* field = onField();
		if (field == nullptr || !pressedAt.has_value() || dropped) {
			return;
		}
		const assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
		moved = moved || glm::distance(*pressedAt, pointer) > registry.snapping().doubleClickDistancePx;
		// Over the middle the pointer is in no direction from it.
		if (!moved || glm::distance(shown(*field, view).middle, pointer) <= registry.rendering().field.rowHandleRadiusPx) {
			return;
		}
		const world::WorldPoint at =
			view.camera.screenToWorld(pointer.x, pointer.y, view.viewportWidth, view.viewportHeight, view.pixelsPerMeter);
		const cedar::Vec2  along(field->frame.metersExact(at) - field->frame.metersExact(middleOf(*field)));
		const std::int32_t rows = rowsAlong(along, registry.snapping(), freeform);
		otherEnd = glm::dot(rowVector(rows), along) < 0.0F;
		turn = FieldRowTurn{.field = on, .rowMillidegrees = rows};
	}

	std::optional<FieldRowTurn> FieldRowHandle::release() {
		const std::optional<FieldRowTurn> turned = turn;
		letGo();
		return turned;
	}

	void FieldRowHandle::drop() {
		dropped = true;
		turn.reset();
	}

	void FieldRowHandle::letGo() {
		pressedAt.reset();
		turn.reset();
	}

	void FieldRowHandle::render(const View& view) {
		const fields::Field* field = onField();
		if (field == nullptr) {
			return;
		}
		const assets::FieldStyle& style = assets::ConstructionRegistry::Get().rendering().field;
		const cedar::Color		  color(style.lineColor.r, style.lineColor.g, style.lineColor.b, 1.0F);
		const Shown				  handle = shown(*field, view);
		cedar::Primitives::drawLine({
			.start = handle.middle,
			.end = handle.grip,
			.style = {.color = color, .width = style.lineWidth},
			.id = "field_row_handle",
			.key = kHandleKey,
		});
		cedar::Primitives::drawCircle({
			.center = handle.grip,
			.radius = style.rowHandleRadiusPx,
			.style = {.fill = color},
			.id = "field_row_grip",
			.key = kHandleKey,
		});
	}

	const fields::Field* FieldRowHandle::onField() const {
		return on != fields::kInvalidField ? store.get(on) : nullptr;
	}

	world::WorldPoint FieldRowHandle::middleOf(const fields::Field& field) {
		if (!middle.has_value() || middleVersion != store.version()) {
			const geometry::Vec2d inside = geometry::interiorPoint(field.ring);
			middle = field.frame.point(glm::dvec2(inside.x, inside.y) / static_cast<double>(geometry::kMillimetersPerMeter));
			middleVersion = store.version();
		}
		return *middle;
	}

	FieldRowHandle::Shown FieldRowHandle::shown(const fields::Field& field, const View& view) {
		const auto toScreen = [&view](const world::WorldPoint& point) {
			return view.camera.worldToScreen(point, view.viewportWidth, view.viewportHeight, view.pixelsPerMeter);
		};
		const world::WorldPoint inside = middleOf(field);
		const cedar::Vec2		rows = rowVector(turn.has_value() ? turn->rowMillidegrees : field.rowMillidegrees);
		const cedar::Vec2		screenMiddle = toScreen(inside);
		const cedar::Vec2		oneMeterOn = toScreen(field.frame.point(field.frame.metersExact(inside) + glm::dvec2(otherEnd ? -rows : rows)));
		const float				length = assets::ConstructionRegistry::Get().rendering().field.rowHandleLengthPx;
		return {.middle = screenMiddle, .grip = screenMiddle + glm::normalize(oneMeterOn - screenMiddle) * length};
	}

} // namespace world_sim
