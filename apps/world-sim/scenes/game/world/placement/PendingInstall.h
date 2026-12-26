#pragma once

// Where a crate waiting to be installed shows its ghost: PlacementSystem draws it there, and SelectionSystem picks it there.

#include <assets/TurnQuanta.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/Transform.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <optional>

namespace world_sim {

	struct PendingInstall {
		world::WorldPoint point;
		uint32_t		  turnQuanta = 0;
	};

	/// The ghost of `entity`, whose crate is `packaged`; none with no spot chosen. It stays while a colonist carries the crate
	/// and sets it up.
	[[nodiscard]] inline std::optional<PendingInstall> pendingInstall(const ecs::World& world, ecs::EntityID entity, const ecs::Packaged& packaged) {
		if (!packaged.targetPosition.has_value()) {
			return std::nullopt;
		}
		const auto* rotation = world.getComponent<ecs::Rotation>(entity);
		const float turn = packaged.targetRotation.value_or(rotation != nullptr ? rotation->radians : 0.0F);
		return PendingInstall{.point = *packaged.targetPosition, .turnQuanta = assets::turnQuantaFromRadians(turn)};
	}

} // namespace world_sim
