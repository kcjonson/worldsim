#include "FieldRowHandle.h"

#include "RowDirection.h"

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <polygon/Region.h>
#include <predicates/Predicates.h>

#include <cedar/primitives/Primitives.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <cstddef>
#include <limits>

namespace world_sim {

	namespace {

		// Over the world, with the selection's outline.
		constexpr int kHandleKey = 100;

		cedar::Vec2 onScreen(const FieldRowHandle::View& view, const world::WorldPoint& point) {
			return view.camera.worldToScreen(point, view.viewportWidth, view.viewportHeight, view.pixelsPerMeter);
		}

		world::WorldPoint underScreen(const FieldRowHandle::View& view, cedar::Vec2 pixels) {
			return view.camera.screenToWorld(pixels.x, pixels.y, view.viewportWidth, view.viewportHeight, view.pixelsPerMeter);
		}

		world::WorldPoint nearestGround(const fields::Field& field, const world::WorldPoint& place) {
			const geometry::Vec2i64 from = field.frame.millimeters(place);
			if (geometry::pointInPolygon(from, field.ring) != geometry::PointInPolygon::Outside) {
				return place;
			}
			glm::dvec2 ground{0.0, 0.0};
			double	   leastMm = std::numeric_limits<double>::infinity();
			for (std::size_t index = 0; index < field.ring.size(); ++index) {
				const geometry::Vec2i64&	 start = field.ring[index];
				const geometry::Vec2i64&	 end = field.ring[(index + 1) % field.ring.size()];
				const geometry::SegmentPoint closest = geometry::closestOnSegment(from, start, end);
				if (closest.distanceMm < leastMm) {
					leastMm = closest.distanceMm;
					ground = glm::dvec2(start.x, start.y) + glm::dvec2(end.x - start.x, end.y - start.y) * closest.t;
				}
			}
			return field.frame.point(ground / static_cast<double>(geometry::kMillimetersPerMeter));
		}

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
		held = Held{.pressedAt = pointer, .foot = footOn(*field, view)};
		moved = false;
		dropped = false;
		return true;
	}

	void FieldRowHandle::drag(const View& view, cedar::Vec2 pointer, bool freeform) {
		const fields::Field* field = onField();
		if (field == nullptr || !held.has_value() || dropped) {
			return;
		}
		const assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
		moved = moved || glm::distance(held->pressedAt, pointer) > registry.snapping().doubleClickDistancePx;
		// Over the foot the pointer is in no direction from it.
		if (!moved || glm::distance(onScreen(view, held->foot), pointer) <= registry.rendering().field.rowHandleRadiusPx) {
			return;
		}
		const cedar::Vec2  along(field->frame.metersExact(underScreen(view, pointer)) - field->frame.metersExact(held->foot));
		const std::int32_t rows = rowsAlong(along, registry.snapping(), freeform);
		otherEnd = glm::dot(rowVector(rows), along) < 0.0F;
		turn = FieldRowTurn{.field = on, .rowMillidegrees = rows};
	}

	std::optional<FieldRowTurn> FieldRowHandle::release(const View& view, cedar::Vec2 pointer, bool freeform) {
		drag(view, pointer, freeform);
		const std::optional<FieldRowTurn> turned = turn;
		letGo();
		return turned;
	}

	void FieldRowHandle::drop() {
		dropped = true;
		turn.reset();
	}

	void FieldRowHandle::letGo() {
		held.reset();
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
			.start = handle.foot,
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

	world::WorldPoint FieldRowHandle::footOn(const fields::Field& field, const View& view) {
		if (held.has_value()) {
			return held->foot;
		}
		if (!middle.has_value() || middleVersion != store.version()) {
			const geometry::Vec2d inside = geometry::interiorPoint(field.ring);
			middle = field.frame.point(glm::dvec2(inside.x, inside.y) / static_cast<double>(geometry::kMillimetersPerMeter));
			middleVersion = store.version();
			nearest.reset();
		}
		const cedar::Vec2 window(static_cast<float>(view.viewportWidth), static_cast<float>(view.viewportHeight));
		const cedar::Vec2 at = onScreen(view, *middle);
		if (at.x >= 0.0F && at.y >= 0.0F && at.x <= window.x && at.y <= window.y) {
			return *middle;
		}
		const world::WorldPoint viewMiddle = underScreen(view, window * 0.5F);
		if (!field.frame.reaches(viewMiddle)) {
			return *middle;
		}
		if (!nearest.has_value() || nearest->viewMiddle != viewMiddle) {
			nearest = Nearest{.viewMiddle = viewMiddle, .ground = nearestGround(field, viewMiddle)};
		}
		return nearest->ground;
	}

	FieldRowHandle::Shown FieldRowHandle::shown(const fields::Field& field, const View& view) {
		const world::WorldPoint standing = footOn(field, view);
		const cedar::Vec2		rows = rowVector(turn.has_value() ? turn->rowMillidegrees : field.rowMillidegrees);
		const cedar::Vec2		foot = onScreen(view, standing);
		const cedar::Vec2		oneMeterOn =
			onScreen(view, field.frame.point(field.frame.metersExact(standing) + glm::dvec2(otherEnd ? -rows : rows)));
		const float length = assets::ConstructionRegistry::Get().rendering().field.rowHandleLengthPx;
		return {.foot = foot, .grip = foot + glm::normalize(oneMeterOn - foot) * length};
	}

} // namespace world_sim
