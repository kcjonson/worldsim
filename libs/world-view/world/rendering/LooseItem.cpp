#include "world/rendering/LooseItem.h"

#include <assets/AssetRegistry.h>
#include <ecs/components/UniqueItem.h>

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
		// Steps of the golden ratio, so things made one after another, which are what lies in a heap, are far apart.
		const uint64_t step = static_cast<uint64_t>(uniqueItem) * 0x9E3779B97F4A7C15ULL;
		const float	   share = static_cast<float>(step >> 40U) / static_cast<float>(1U << 24U);
		return {
			.templateId = registry.garmentTemplate(defName, item != nullptr ? item->material : std::string()),
			.turnRadians = (2.0F * share - 1.0F) * kMostTurn,
		};
	}

} // namespace worldview
