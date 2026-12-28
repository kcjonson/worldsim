#include "FieldEntity.h"

#include "FieldGround.h"

#include <core/Vec2i64.h>
#include <ecs/ChunkHolding.h>
#include <ecs/World.h>
#include <ecs/components/FieldArea.h>
#include <ecs/systems/ConstructionSystem.h>
#include <polygon/Region.h>
#include <world/chunk/HoldKind.h>

#include <glm/vec2.hpp>

#include <utility>

namespace fields {

	namespace {

		world::WorldPoint placeInside(const Field& field) {
			const geometry::Vec2d inside = geometry::interiorPoint(field.ring);
			return field.frame.point(glm::dvec2(inside.x, inside.y) / static_cast<double>(geometry::kMillimetersPerMeter));
		}

	} // namespace

	FieldStore::Added makeField(
		ecs::World&						world,
		FieldStore&						store,
		const construction::DrawnAreas& areas,
		const world::Frame&				frame,
		const geometry::Ring&			ring,
		std::int32_t					rowMillidegrees
	) {
		// The shape first: a ring too big for its frame has no ground to ask of.
		if (std::string refusal = store.shapeRefusal(ring); !refusal.empty()) {
			return {.refusal = std::move(refusal)};
		}
		if (std::string refusal = judgeGround(world, areas, frame, ring); !refusal.empty()) {
			return {.refusal = std::move(refusal)};
		}
		FieldStore::Added added = store.add(frame, ring, rowMillidegrees);
		if (!added.refusal.empty()) {
			return added;
		}
		const Field&		field = *store.get(added.id);
		const ecs::EntityID entity = world.createEntity();
		world.addComponent<ecs::FieldArea>(entity, ecs::FieldArea{.fieldId = field.id});
		// A body just outside can lie over the edge, so it holds as far round as a building site does.
		const world::WorldPoint at = placeInside(field);
		ecs::setChunkHolder(
			world,
			entity,
			at,
			{.kind = world::HoldKind::Field, .footprint = ecs::footprintAround(at, field.outline, ecs::siteScanReachMeters())}
		);
		store.setEntity(field.id, entity);
		return added;
	}

	std::string removeField(ecs::World& world, FieldStore& store, FieldId id) {
		const Field* field = store.get(id);
		if (field != nullptr) {
			if (auto* construction = world.tryGetSystem<ecs::ConstructionSystem>()) {
				construction->letGoOf(field->entity);
			}
			world.destroyEntity(field->entity);
		}
		return store.remove(id);
	}

} // namespace fields
