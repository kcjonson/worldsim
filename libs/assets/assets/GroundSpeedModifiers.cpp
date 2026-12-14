#include "assets/GroundSpeedModifiers.h"

#include "assets/AssetRegistry.h"

#include <string>

namespace assets {

	world::SurfaceSpeedModifiers groundSpeedModifiers(const AssetRegistry& registry, float wadingSpeedModifier) {
		world::SurfaceSpeedModifiers modifiers;
		modifiers.fill(1.0F);
		for (const std::string& name : registry.getDefinitionNames()) {
			const AssetDefinition* def = registry.getDefinition(name);
			if (def->role == AssetRole::Ground && def->ground.surface.has_value()) {
				modifiers[static_cast<std::size_t>(*def->ground.surface)] = def->ground.speedModifier;
			}
		}
		modifiers[static_cast<std::size_t>(world::Surface::Water)] = wadingSpeedModifier;
		return modifiers;
	}

} // namespace assets
