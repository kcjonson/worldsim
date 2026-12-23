#include "world/rendering/LooseItem.h"

#include <assets/AssetRegistry.h>
#include <ecs/components/UniqueItem.h>
#include <utils/WorldHash.h>

namespace worldview {

	namespace {
		// Radians either way from upright: far enough that no two in a heap line up, and not so far that a shirt no longer
		// reads as one.
		constexpr float kMostTurn = 0.7F;
	} // namespace

	LooseItem looseItem(const ecs::World& world, const std::string& defName, assets::TreeTraits traits, ecs::EntityID uniqueItem) {
		assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = registry.getDefinition(defName);
		if (def == nullptr || def->garment == nullptr) {
			return {.templateId = registry.templateId(defName, traits)};
		}
		const auto*	   item = world.getComponent<ecs::UniqueItem>(uniqueItem);
		constexpr auto kSteps = uint64_t{1024};
		const float	   share = static_cast<float>(foundation::hashCombine(uniqueItem, 0) % kSteps) / static_cast<float>(kSteps - 1);
		return {
			.templateId = registry.garmentTemplate(defName, item != nullptr ? item->material : std::string()),
			.turnRadians = (2.0F * share - 1.0F) * kMostTurn,
		};
	}

} // namespace worldview
