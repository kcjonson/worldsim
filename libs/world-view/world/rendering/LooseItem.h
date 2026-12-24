#pragma once

// How a loose thing on the ground looks: what it is made of and which way it lies. The renderer, the hit-test, the
// outline, and the arms that carry it all ask here.

#include <assets/TreeTraits.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <cstdint>
#include <string>

namespace worldview {

	struct LooseItem {
		uint32_t templateId = 0;
		float	 turnRadians = 0.0F;
	};

	/// `uniqueItem` is the thing itself when its definition stacks to 1 (ResourceStack, ItemStack). A garment is drawn in
	/// the material that one is made of and lies at an angle of its own, the same wherever it is put down; anything else is
	/// its def's template, square on.
	[[nodiscard]] LooseItem looseItem(const ecs::World& world, const std::string& defName, assets::TreeTraits traits, ecs::EntityID uniqueItem);

} // namespace worldview
